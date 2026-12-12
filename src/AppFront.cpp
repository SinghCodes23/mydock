#include <windows.h>

#include <propidl.h>
#include <propsys.h>
#include <propkey.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

#include "AppVolume.h"

using Microsoft::WRL::ComPtr;

// Bring the app that is playing to the front. The id is what Windows media reports ("Spotify.exe", "Chrome",
// "MSEdge", "Brave", a packaged "Pkg_hash!App", a browser's hex id ...), so it is matched three ways: the window's own
// app id, the program's name, and a loose "the id contains the program's name". Closed to the tray (no window at all)?
// Then the program is started again, which tells the running copy to show itself.
namespace {

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

// Debug builds only, and only to the debugger. Nothing is written to disk, and titles / tab names are never logged
// (they can reveal what the user is reading or whose mail is open).
#ifdef _DEBUG
void Log(const std::wstring& line) { OutputDebugStringW((L"[AppFront] " + line + L"\n").c_str()); }
#else
inline void Log(const std::wstring&) {}
#endif

std::wstring StemOf(std::wstring exe) {
    exe = Lower(exe);
    if (exe.size() > 4 && exe.compare(exe.size() - 4, 4, L".exe") == 0) exe.erase(exe.size() - 4);
    return exe;
}

std::wstring ExeFromId(std::wstring id) {
    const size_t bang = id.rfind(L'!');
    if (bang != std::wstring::npos) id = id.substr(bang + 1);
    const size_t slash = id.find_last_of(L"\\/");
    if (slash != std::wstring::npos) id = id.substr(slash + 1);
    id = Lower(id);
    if (id.size() < 4 || id.compare(id.size() - 4, 4, L".exe") != 0) id += L".exe";
    return id;
}

std::wstring PathOf(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    wchar_t p[MAX_PATH * 2] = {};
    DWORD n = (DWORD)std::size(p);
    std::wstring out;
    if (QueryFullProcessImageNameW(h, 0, p, &n)) out.assign(p, n);
    CloseHandle(h);
    return out;
}

std::wstring NameOf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return Lower(slash == std::wstring::npos ? path : path.substr(slash + 1));
}

std::wstring WindowAumid(HWND h) {
    std::wstring out;
    ComPtr<IPropertyStore> ps;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&ps))) && ps) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) out = pv.pwszVal;
        PropVariantClear(&pv);
    }
    return Lower(out);
}

// Firefox reports its media session as a bare hex string.
bool IsHexId(const std::wstring& id) {
    if (id.size() < 12) return false;
    for (wchar_t ch : id) if (!iswxdigit(ch)) return false;
    return true;
}

// 0 = the window's app id is the id, 1 = same program name, 2 = loose, -1 = unrelated
int Rank(const std::wstring& idl, const std::wstring& exe, const std::wstring& winExe, const std::wstring& winAumid) {
    if (!winAumid.empty() && winAumid == idl) return 0;
    if (!winExe.empty() && winExe == exe) return 1;
    if (winExe == L"firefox.exe" && IsHexId(idl)) return 1;
    const std::wstring stem = StemOf(winExe);
    if (stem.size() >= 4 && idl.find(stem) != std::wstring::npos) return 2;
    return -1;
}

struct Ctx {
    std::wstring idl, exe, hint;
    HWND best = nullptr;
    int bestRank = 9;
    bool bestHint = false;
};

BOOL CALLBACK Enum(HWND h, LPARAM l) {
    auto* c = reinterpret_cast<Ctx*>(l);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    wchar_t title[512] = {};
    if (GetWindowTextW(h, title, (int)std::size(title)) == 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    const int r = Rank(c->idl, c->exe, NameOf(PathOf(pid)), WindowAumid(h));
    if (r < 0) return TRUE;
    bool hint = false;
    if (!c->hint.empty()) hint = Lower(title).find(c->hint) != std::wstring::npos;
    if (!c->best || (hint && !c->bestHint) || (hint == c->bestHint && r < c->bestRank)) {
        c->best = h;
        c->bestRank = r;
        c->bestHint = hint;
    }
    return TRUE;
}

void Raise(HWND w) {
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    const HWND fg = GetForegroundWindow();
    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    const bool attached = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);  // the notch never owns the foreground
    AllowSetForegroundWindow(ASFW_ANY);
    BringWindowToTop(w);
    if (!SetForegroundWindow(w)) {
        keybd_event(VK_MENU, 0, 0, 0);
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
        SetForegroundWindow(w);
    }
    if (attached) AttachThreadInput(me, fgThread, FALSE);
}


bool IsBrowserExe(const std::wstring& exe) {
    static const wchar_t* k[] = {L"chrome.exe", L"msedge.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe", L"firefox.exe"};
    for (auto* n : k) if (exe == n) return true;
    return false;
}

struct WinList {
    const Ctx* c;
    std::vector<HWND> v;
};

BOOL CALLBACK EnumBrowser(HWND h, LPARAM l) {
    auto* w = reinterpret_cast<WinList*>(l);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    if (GetWindowTextLengthW(h) == 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    const std::wstring exe = NameOf(PathOf(pid));
    if (!IsBrowserExe(exe)) return TRUE;
    if (Rank(w->c->idl, w->c->exe, exe, WindowAumid(h)) < 0) return TRUE;
    w->v.push_back(h);
    return TRUE;
}

// Lowercase, punctuation and runs of spaces collapsed to one space (non-ASCII letters are kept), so "A | B" and "A  B" compare equal.
std::wstring Norm(const std::wstring& in) {
    std::wstring o;
    bool sp = true;
    for (wchar_t ch : in) {
        const bool sep = ch < 128 && !iswalnum(ch);
        if (sep) {
            if (!sp) { o += L' '; sp = true; }
        } else {
            o += (wchar_t)towlower(ch);
            sp = false;
        }
    }
    if (!o.empty() && o.back() == L' ') o.pop_back();
    return o;
}

// How well a tab's name fits the playing title: 1000 = the whole title is in the name, otherwise the share of the title's words found (0-100).
int TitleScore(const std::wstring& tabNorm, const std::wstring& hintNorm) {
    if (hintNorm.empty() || tabNorm.empty()) return 0;
    if (tabNorm.find(hintNorm) != std::wstring::npos) return 1000;
    int words = 0, hit = 0;
    size_t i = 0;
    while (i < hintNorm.size()) {
        size_t j = hintNorm.find(L' ', i);
        if (j == std::wstring::npos) j = hintNorm.size();
        const std::wstring w = hintNorm.substr(i, j - i);
        if (!w.empty()) {
            ++words;
            if (tabNorm.find(w) != std::wstring::npos) ++hit;
        }
        i = j + 1;
    }
    if (words == 0) return 0;
    const int pct = hit * 100 / words;
    return (pct >= 60 && hit >= std::min(words, 2)) ? pct : 0;
}

// One pass over a browser window's tabs. Returns 1 = selected, 0 = tabs seen but no match, -1 = nothing seen.
int TryTabs(IUIAutomation* ua, HWND win, const std::wstring& hintNorm, int* tabCount) {
    if (tabCount) *tabCount = 0;
    ComPtr<IUIAutomationElement> root;
    if (FAILED(ua->ElementFromHandle(win, &root)) || !root) return -1;

    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = UIA_TabItemControlTypeId;
    ComPtr<IUIAutomationCondition> isTabItem;
    if (FAILED(ua->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &isTabItem))) return -1;

    // First the tab strip (fast), then the whole window in case the strip was not the right control.
    std::vector<ComPtr<IUIAutomationElement>> scopes;
    v.lVal = UIA_TabControlTypeId;
    ComPtr<IUIAutomationCondition> isTabStrip;
    ComPtr<IUIAutomationElement> strip;
    if (SUCCEEDED(ua->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &isTabStrip)) &&
        SUCCEEDED(root->FindFirst(TreeScope_Descendants, isTabStrip.Get(), &strip)) && strip)
        scopes.push_back(strip);
    scopes.push_back(root);

    bool seen = false;
    ComPtr<IUIAutomationElement> best, audio;
    int bestScore = 0;
    for (auto& scope : scopes) {
        ComPtr<IUIAutomationElementArray> arr;
        if (FAILED(scope->FindAll(TreeScope_Descendants, isTabItem.Get(), &arr)) || !arr) continue;
        int n = 0;
        arr->get_Length(&n);
        if (tabCount) *tabCount = std::max(*tabCount, n);
        Log(L"tabs seen: " + std::to_wstring(n));
        for (int i = 0; i < n; ++i) {
            ComPtr<IUIAutomationElement> e;
            if (FAILED(arr->GetElement(i, &e)) || !e) continue;
            seen = true;
            BSTR name = nullptr;
            e->get_CurrentName(&name);
            const std::wstring nm = name ? std::wstring(name, SysStringLen(name)) : std::wstring();
            SysFreeString(name);
            const std::wstring nn = Norm(nm);
            const int sc = TitleScore(nn, hintNorm);
            if (sc > bestScore) { bestScore = sc; best = e; }
            if (!audio && nn.find(L"audio playing") != std::wstring::npos) audio = e;
        }
        if (best) break;
    }
    ComPtr<IUIAutomationElement> pick = best ? best : audio;  // the tab named like the song, else the one marked as playing audio
    if (pick) {
        ComPtr<IUIAutomationSelectionItemPattern> sel;
        if (SUCCEEDED(pick->GetCurrentPatternAs(UIA_SelectionItemPatternId, IID_PPV_ARGS(&sel))) && sel && SUCCEEDED(sel->Select())) return 1;
        ComPtr<IUIAutomationInvokePattern> inv;
        if (SUCCEEDED(pick->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&inv))) && inv && SUCCEEDED(inv->Invoke())) return 1;
    }

    return seen ? 0 : -1;
}

// Finds the tab for the playing song in this browser window and selects it.
bool SelectTabByName(HWND win, const std::wstring& hint) {
    const std::wstring hintNorm = Norm(hint);
    // COM may not be set up on the thread that handles the click; join it if needed.
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninit = hrInit == S_OK || hrInit == S_FALSE;
    bool ok = false;
    ComPtr<IUIAutomation> ua;
    const HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ua));
    if (FAILED(hr) || !ua) {
        Log(L"UI Automation could not be created");
    } else {
        // Chromium builds its tab list gradually once a client asks for it, so a first pass can see only some tabs: retry,
        // but stop as soon as the number of tabs stops changing.
        int prev = -1;
        for (int attempt = 0; attempt < 3 && !ok; ++attempt) {
            if (attempt == 0) SendMessageTimeoutW(win, WM_GETOBJECT, 0, (LPARAM)OBJID_CLIENT, SMTO_ABORTIFHUNG, 200, nullptr);
            else Sleep(200);
            int cnt = 0;
            ok = TryTabs(ua.Get(), win, hintNorm, &cnt) == 1;
            if (!ok && attempt >= 1 && cnt == prev) break;
            prev = cnt;
        }
    }
    if (uninit) CoUninitialize();
    return ok;
}

std::wstring TitleOf(HWND h) {
    wchar_t t[512] = {};
    GetWindowTextW(h, t, (int)std::size(t));
    return t;
}

void CtrlKey(WORD vk) {
    INPUT in[4] = {};
    in[0].type = in[1].type = in[2].type = in[3].type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_CONTROL;
    in[1].ki.wVk = vk;
    in[2].ki.wVk = vk;  in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].ki.wVk = VK_CONTROL;  in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, in, sizeof(INPUT));
}

// Last resort, independent of the tab layout: step through the tabs with Ctrl+PageDown until the window title is the song's.
// Only sends keys while this browser window really is the foreground window.
bool CycleToTitle(HWND win, const std::wstring& hint) {
    const std::wstring hintNorm = Norm(hint);
    Raise(win);
    Sleep(120);
    if (GetForegroundWindow() != win) { Log(L"cycle: browser is not in the foreground, not sending keys"); return false; }
    const std::wstring start = Norm(TitleOf(win));
    if (TitleScore(start, hintNorm) > 0) { Log(L"cycle: already on the right tab"); return true; }
    for (int i = 0; i < 25; ++i) {
        if (GetForegroundWindow() != win) return false;
        CtrlKey(VK_NEXT);
        Sleep(90);
        const std::wstring now = Norm(TitleOf(win));
        if (TitleScore(now, hintNorm) > 0) { Log(L"cycle: found after " + std::to_wstring(i + 1) + L" tab(s)"); return true; }
        if (now == start) break;  // went all the way round
    }
    Log(L"cycle: no tab title matched");
    return false;
}
}  // namespace

bool AppBringToFront(const std::wstring& appId, const std::wstring& hint) {
    if (appId.empty()) return false;
    Ctx c;
    c.idl = Lower(appId);
    c.exe = ExeFromId(appId);
    c.hint = Lower(hint);
    Log(L"click: id=" + appId);
    if (c.hint.size() >= 2) {  // a browser: find the tab playing this title in any of its windows
        WinList wl{&c, {}};
        EnumWindows(EnumBrowser, reinterpret_cast<LPARAM>(&wl));
        Log(L"browser windows found: " + std::to_wstring(wl.v.size()));
        for (HWND w : wl.v) {
            if (SelectTabByName(w, c.hint)) {
                Log(L"tab selected");
                Raise(w);
                return true;
            }
        }
        for (HWND w : wl.v) {
            if (CycleToTitle(w, c.hint)) return true;
        }
    }
    EnumWindows(Enum, reinterpret_cast<LPARAM>(&c));
    if (c.best) {
        Raise(c.best);
        return true;
    }
    // no visible window: it may be sitting in the tray. Start the program the way the Start menu does, so the running copy
    // shows itself properly (forcing a hidden Chromium window visible leaves it half-drawn and unclickable).
    if (appId.find(L'!') != std::wstring::npos) {  // a packaged / Store app: activate it by its app id
        const HINSTANCE r = ShellExecuteW(nullptr, L"open", (L"shell:AppsFolder\\" + appId).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if ((INT_PTR)r > 32) return true;
    }
    std::wstring path;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{sizeof(pe)};
        int bestRank = 9;
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            const int r = Rank(c.idl, c.exe, Lower(pe.szExeFile), L"");
            if (r < 0 || r >= bestRank) continue;
            const std::wstring p = PathOf(pe.th32ProcessID);
            if (p.empty()) continue;
            path = p;
            bestRank = r;
        }
        CloseHandle(snap);
    }
    if (!path.empty()) {
        ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (appId.find(L'!') != std::wstring::npos) {  // a packaged app that is not running: open it by its id
        ShellExecuteW(nullptr, L"open", (L"shell:AppsFolder\\" + appId).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    return false;
}
