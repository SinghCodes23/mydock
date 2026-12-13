// mydock_control.exe: the settings app (Phase 5 starts here). Edits %AppData%\mydock\config.json and tells the running notch to reload.
// Plain Win32 + GDI, dark and white to match the notch. Each click saves at once; there is no OK button.
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shellscalingapi.h>

#include <memory>

#include "Update.h"
#include "Version.h"
#include <tlhelp32.h>

#include <vector>

#include <algorithm>
#include <cmath>
#include <string>

#include "Config.h"

using namespace mydock;

namespace {

constexpr UINT WM_RELOAD_CONFIG = WM_APP + 27;  // must match NotchWindow.cpp
constexpr wchar_t kNotchClass[] = L"MyDockNotchWindow";

Config g_cfg;
std::vector<std::wstring> g_folders;  // the folders the launcher's file search covers
float g_s = 1.f;  // DPI scale
int g_hot = -1;   // hovered hit id

struct Hit { RECT r; int id; };
Hit g_hits[160];
int g_nHits = 0;

int S(int v) { return (int)std::lround(v * g_s); }

void Notify() {
    g_cfg.Save();
    if (HWND w = FindWindowW(kNotchClass, nullptr)) PostMessageW(w, WM_RELOAD_CONFIG, 0, 0);
}

void NotifyFull() {  // settings the notch only picks up through the full-config pulse (context rules, tray icon)
    g_cfg.Save();
    if (HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\MyDockConfigChanged")) { SetEvent(e); CloseHandle(e); }
}

void Fill(HDC dc, RECT r, COLORREF c, int radius) {
    HBRUSH b = CreateSolidBrush(c);
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

COLORREF Grey(int v) { return RGB(v, v, v); }

void Label(HDC dc, const wchar_t* t, RECT r, COLORREF c, HFONT f, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SetTextColor(dc, c);
    HGDIOBJ of = SelectObject(dc, f);
    DrawTextW(dc, t, -1, &r, fmt);
    SelectObject(dc, of);
}

void Toggle(HDC dc, int x, int y, bool on, int id) {
    RECT r{x, y, x + S(44), y + S(24)};
    Fill(dc, r, on ? Grey(235) : Grey(58), S(12));
    const int kx = on ? r.right - S(22) : r.left + S(2);
    RECT k{kx, r.top + S(2), kx + S(20), r.bottom - S(2)};
    Fill(dc, k, on ? Grey(20) : Grey(150), S(10));
    g_hits[g_nHits++] = {r, id};
}

int g_tab = 7;      // 7 Home, 0 General, 1 Notifications, 2 Launcher, 3 Slides, 4 Music, 5 Game mode, 6 Hotkeys
int g_cap = -1;     // Hotkeys page: the row waiting for a key combination (-1 = none)
std::wstring g_updMsg;   // result of the last "Check now" (this window only; nothing is saved)
bool g_updNewer = false;
constexpr UINT WM_UPDATE_RESULT = WM_APP + 1;
int g_scroll = 0;   // pixels the page is scrolled
int g_contentH = 0; // height of the current page
constexpr int kNav = 8;
constexpr int kOrder[kNav] = {7, 0, 1, 2, 3, 4, 5, 6};  // sidebar order -> page id

void FoldersChanged(HWND) {
    g_cfg.searchFolders = g_folders;
    Notify();
}

void AddFolder(HWND h) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return;
    DWORD opt = 0;
    d->GetOptions(&opt);
    d->SetOptions(opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(L"Choose a folder for the launcher to search");
    if (SUCCEEDED(d->Show(h))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it)) && it) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                std::wstring f = p;
                CoTaskMemFree(p);
                while (f.size() > 3 && (f.back() == L'\\' || f.back() == L'/')) f.pop_back();
                bool have = false;
                for (const auto& e : g_folders) if (_wcsicmp(e.c_str(), f.c_str()) == 0) have = true;
                if (!have && g_folders.size() < 30) { g_folders.push_back(f); FoldersChanged(h); }
            }
            it->Release();
        }
    }
    d->Release();
}

std::wstring PinName(const std::wstring& t) {  // a readable name for a pinned app's target
    std::wstring n = t;
    const size_t sl = n.find_last_of(L"\\/!");
    if (sl != std::wstring::npos) n = n.substr(sl + 1);
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".exe") == 0) n.resize(n.size() - 4);
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".lnk") == 0) n.resize(n.size() - 4);
    return n.empty() ? t : n;
}

const wchar_t* SlideTitle(const std::wstring& id) {
    if (id == L"music") return L"Music";
    if (id == L"controls") return L"Control Center";
    if (id == L"clock") return L"Clock & Focus";
    if (id == L"clipboard") return L"Files & clipboard";
    return id.c_str();
}

bool ShownSlide(const std::wstring& id) { return id != L"dock" && id != L"launcher" && id != L"clipboard"; }

// "app=mute" / "app=bell@epoch"  ->  name + what happens
void RuleText(const std::wstring& r, std::wstring& name, std::wstring& what) {
    const size_t eq = r.find(L'=');
    name = eq == std::wstring::npos ? r : r.substr(0, eq);
    std::wstring m = eq == std::wstring::npos ? L"" : r.substr(eq + 1);
    const size_t at = m.find(L'@');
    const bool timed = at != std::wstring::npos;
    if (timed) m.resize(at);
    what = m == L"mute" ? L"Muted" : L"Bell only (no banner)";
    if (timed) what += L", for a while";
}

struct Palette {
    COLORREF side = RGB(15, 15, 16), page = RGB(11, 11, 12), card = RGB(22, 22, 24), line = RGB(36, 36, 38);
};

void Paint(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ obm = SelectObject(mem, bm);
    const Palette P;
    HBRUSH bg = CreateSolidBrush(P.page);
    FillRect(mem, &rc, bg);
    DeleteObject(bg);
    SetBkMode(mem, TRANSPARENT);
    g_nHits = 0;

    auto font = [&](int px, int weight, const wchar_t* face = L"Segoe UI") {
        return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    };
    HFONT fT = font(26, FW_SEMIBOLD), fH = font(13, FW_SEMIBOLD), fB = font(13, FW_NORMAL), fS = font(12, FW_NORMAL), fN = font(14, FW_NORMAL),
          fI = font(16, FW_NORMAL, L"Segoe Fluent Icons");

    // ---- sidebar
    const int sideW = S(206);
    RECT sr{0, 0, sideW, rc.bottom};
    HBRUSH sb = CreateSolidBrush(P.side);
    FillRect(mem, &sr, sb);
    DeleteObject(sb);
    {
        HPEN lp = CreatePen(PS_SOLID, 1, P.line);
        HGDIOBJ op = SelectObject(mem, lp);
        MoveToEx(mem, sideW - 1, 0, nullptr);
        LineTo(mem, sideW - 1, rc.bottom);
        SelectObject(mem, op);
        DeleteObject(lp);
    }
    Label(mem, L"Settings", {S(26), S(26), sideW - S(10), S(62)}, Grey(245), fT);
    static const wchar_t* kNavName[kNav] = {L"General", L"Notifications", L"Launcher", L"Slides", L"Music", L"Game mode", L"Hotkeys", L"Home"};
    static const wchar_t* kNavIcon[kNav] = {L"", L"", L"", L"", L"", L"", L"\ue765"};
    for (int pos = 0; pos < kNav; ++pos) {
        const int i = kOrder[pos];
        RECT r{S(12), S(82) + pos * S(42), sideW - S(12), S(82) + pos * S(42) + S(38)};
        const bool sel = g_tab == i;
        if (sel) Fill(mem, r, Grey(34), S(10));
        else if (g_hot == 300 + i) Fill(mem, r, Grey(24), S(10));
        Label(mem, kNavIcon[i], {r.left + S(12), r.top, r.left + S(40), r.bottom}, sel ? Grey(245) : Grey(150), fI, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        Label(mem, kNavName[i], {r.left + S(44), r.top, r.right, r.bottom}, sel ? Grey(250) : Grey(175), fH, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        g_hits[g_nHits++] = {r, 300 + i};
    }

    // ---- page (scrolls); everything is laid out twice: once to learn the card heights, once to draw
    const int vx = sideW + S(28), vw = rc.right - vx - S(28);
    IntersectClipRect(mem, sideW, 0, rc.right, rc.bottom);
    static std::vector<int> cardH;
    int cardNo = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const bool draw = pass == 1;
        int y = S(28) - g_scroll;
        cardNo = 0;
        int cardTop = 0, rowsInCard = 0;

        auto textH = [&](const wchar_t* t, int width, HFONT f) {
            RECT r{0, 0, std::max(width, 10), 0};
            HGDIOBJ of = SelectObject(mem, f);
            DrawTextW(mem, t, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_LEFT);
            SelectObject(mem, of);
            return (int)(r.bottom - r.top);
        };
        auto textW = [&](const wchar_t* t, HFONT f) {
            RECT r{0, 0, 0, 0};
            HGDIOBJ of = SelectObject(mem, f);
            DrawTextW(mem, t, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_LEFT);
            SelectObject(mem, of);
            return (int)(r.right - r.left);
        };
        auto pageTitle = [&](const wchar_t* t) {
            if (draw) Label(mem, t, {vx, y, vx + vw, y + S(40)}, Grey(250), fT);
            y += S(52);
        };
        auto section = [&](const wchar_t* t) {
            y += S(6);
            if (draw) Label(mem, t, {vx + S(4), y, vx + vw, y + S(20)}, Grey(115), fS);
            y += S(26);
        };
        auto beginCard = [&] {
            cardTop = y;
            rowsInCard = 0;
        };
        auto endCard = [&] {
            const int hh = y - cardTop;
            if (!draw) cardH.push_back(hh);
            ++cardNo;
            y += S(18);
        };
        // one row; returns its rectangle. ctrlW = width kept free at the right for the control.
        auto row = [&](const wchar_t* title, const wchar_t* desc, int ctrlW) -> RECT {
            const int textW = vw - S(36) - ctrlW - S(16);
            const int dh = desc && desc[0] ? textH(desc, textW, fS) : 0;
            const int hh = std::max(S(52), S(14) + S(20) + (dh ? S(2) + dh : 0) + S(14));
            RECT r{vx, y, vx + vw, y + hh};
            if (draw) {
                if (rowsInCard == 0) {  // the card background, drawn once with the first row
                    const size_t idx = (size_t)cardNo;
                    const int ch = idx < cardH.size() ? cardH[idx] : hh;
                    Fill(mem, {vx, y, vx + vw, y + ch}, P.card, S(14));
                } else {
                    RECT ln{vx + S(1), y, vx + vw - S(1), y + 1};
                    HBRUSH lb = CreateSolidBrush(P.line);
                    FillRect(mem, &ln, lb);
                    DeleteObject(lb);
                }
                const int ty = dh ? r.top + S(14) : r.top + (hh - S(20)) / 2;
                Label(mem, title, {vx + S(18), ty, vx + S(18) + textW, ty + S(20)}, Grey(242), fH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                if (dh) {
                    RECT dr{vx + S(18), ty + S(22), vx + S(18) + textW, ty + S(22) + dh};
                    Label(mem, desc, dr, Grey(125), fS, DT_LEFT | DT_WORDBREAK);
                }
            }
            ++rowsInCard;
            y += hh;
            return r;
        };
        auto toggleAt = [&](const RECT& r, bool on, int id) {
            if (draw) Toggle(mem, r.right - S(18) - S(44), (r.top + r.bottom) / 2 - S(12), on, id);
        };
        auto buttonAt = [&](const RECT& r, const wchar_t* t, int id) {
            const int bw = textW(t, fH) + S(28);
            RECT b{r.right - S(18) - bw, (r.top + r.bottom) / 2 - S(15), r.right - S(18), (r.top + r.bottom) / 2 + S(15)};
            if (draw) {
                Fill(mem, b, g_hot == id ? Grey(250) : Grey(228), S(9));
                Label(mem, t, b, Grey(15), fH, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                g_hits[g_nHits++] = {b, id};
            }
        };
        auto iconBtn = [&](RECT b, const wchar_t* t, int id, bool on) {
            if (!draw) return;
            Fill(mem, b, !on ? Grey(28) : (g_hot == id ? Grey(64) : Grey(40)), S(8));
            Label(mem, t, b, on ? Grey(225) : Grey(75), fH, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (on) g_hits[g_nHits++] = {b, id};
        };
        auto segW = [&](const wchar_t* const* labels, int n) {
            int w = S(8);
            for (int i = 0; i < n; ++i) w += textW(labels[i], fS) + S(26);
            return w;
        };
        auto segAt = [&](const RECT& r, const wchar_t* const* labels, int n, int sel, int baseId) {
            const int tw = segW(labels, n);
            RECT box{r.right - S(18) - tw, (r.top + r.bottom) / 2 - S(16), r.right - S(18), (r.top + r.bottom) / 2 + S(16)};
            if (!draw) return;
            Fill(mem, box, Grey(32), S(10));
            int x = box.left + S(4);
            for (int i = 0; i < n; ++i) {
                const int iw = textW(labels[i], fS) + S(26);
                RECT it{x, box.top + S(4), x + iw, box.bottom - S(4)};
                const bool on = sel == i;
                if (on) Fill(mem, it, Grey(240), S(7));
                else if (g_hot == baseId + i) Fill(mem, it, Grey(48), S(7));
                Label(mem, labels[i], it, on ? Grey(15) : Grey(200), fS, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                g_hits[g_nHits++] = {it, baseId + i};
                x += iw;
            }
        };

        if (g_tab == 7) {
            pageTitle(L"Home");
            section(L"Everything at a glance");
            beginCard();
            struct MT { const wchar_t* t; const wchar_t* d; bool on; int id; };
            const MT mt[] = {
                {L"Show other apps' notifications", L"Reads Windows notifications into the notch and the bell.", g_cfg.notifListen, 1},
                {L"Open when you hover", L"Rest on the idle notch to open it.", g_cfg.expandOnHover, 33},
                {L"Time on the idle pill", L"Off: the idle pill shows the app name.", g_cfg.idleClock, 32},
                {L"Step aside for games and fullscreen video", L"The notch goes dormant so nothing gets in the way.", g_cfg.gameDormantMode, 1041},
                {L"Best performance in Game mode", L"Only while plugged in. Switch Game mode itself from the Control Center.", g_cfg.gameBoost, 30},
                {L"Tray icon", L"The small icon by the clock: hide, Do Not Disturb, quit.", g_cfg.trayIcon, 1042},
                {L"Look for updates once a week", L"Asks GitHub for the newest version, then offers to open the download page. Nothing else is sent.", g_cfg.updateCheck, 1044}};
            for (const auto& m : mt) {
                RECT r = row(m.t, m.d, S(44));
                toggleAt(r, m.on, m.id);
            }
            endCard();
            section(L"Updates");
            beginCard();
            {
                RECT u = row((std::wstring(L"mydock ") + kVersion).c_str(), g_updMsg.empty() ? L"Press Check now to look for a newer version." : g_updMsg.c_str(), g_updNewer ? S(200) : S(110));
                buttonAt(u, L"Check now", 1045);
                if (g_updNewer) {
                    RECT u2 = u;
                    u2.right -= S(116);
                    buttonAt(u2, L"Download", 1046);
                }
            }
            endCard();
            section(L"Shortcuts");
            beginCard();
            const std::wstring* hv[5] = {&g_cfg.launcherHotkey, &g_cfg.micMuteHotkey, &g_cfg.hideHotkey, &g_cfg.lyricsHotkey, &g_cfg.clipboardHotkey};
            static const wchar_t* hl[5] = {L"Launcher", L"Mute microphone", L"Hide / show notch", L"Lyrics", L"Clipboard"};
            for (int i = 0; i < 5; ++i) {
                RECT r = row(hl[i], nullptr, S(170));
                if (draw) Label(mem, hv[i]->empty() ? L"Off" : hv[i]->c_str(), {r.right - S(18) - S(160), r.top, r.right - S(18), r.bottom}, Grey(185), fS, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
            RECT hk = row(L"Change shortcuts", nullptr, S(110));
            buttonAt(hk, L"Open", 1043);
            endCard();
            section(L"Files");
            beginCard();
            RECT c = row(L"Where your settings live", L"Every change is saved at once.", S(130));
            buttonAt(c, L"Open folder", 40);
            endCard();
        } else if (g_tab == 0) {
            pageTitle(L"General");
            section(L"Clock");
            beginCard();
            RECT a = row(L"24-hour clock", L"Used by the idle pill and the Clock slide.", S(44));
            toggleAt(a, g_cfg.clock24h, 31);
            RECT b = row(L"Show the time on the idle pill", L"Off: the idle pill shows the app name instead.", S(44));
            toggleAt(b, g_cfg.idleClock, 32);
            endCard();
            section(L"Notch");
            beginCard();
            RECT hv = row(L"Open when you hover", L"Rest the cursor on the idle notch and it opens. Off: click it (or use the hotkey) to open.", S(44));
            toggleAt(hv, g_cfg.expandOnHover, 33);
            static const wchar_t* hn[3] = {L"Quick", L"Normal", L"Slow"};
            const int hsel = g_cfg.hoverDelayMs <= 180 ? 0 : g_cfg.hoverDelayMs <= 320 ? 1 : 2;
            RECT hd = row(L"How long to rest before it opens", L"Slow avoids opening when the cursor only passes over.", segW(hn, 3) + S(16));
            segAt(hd, hn, 3, hsel, 34);
            endCard();
            section(L"Settings file");
            beginCard();
            RECT c = row(L"Where your settings live", L"Every change here is saved at once and applied to the running notch.", S(110));
            buttonAt(c, L"Open folder", 40);
            endCard();
        } else if (g_tab == 1) {
            pageTitle(L"Notifications");
            section(L"Banner");
            beginCard();
            RECT a = row(L"Show other apps' notifications", L"Reads Windows notifications and shows them in the notch.", S(44));
            toggleAt(a, g_cfg.notifListen, 1);
            static const wchar_t* pv[3] = {L"Full", L"Sender only", L"Hidden"};
            RECT b = row(L"Preview", L"How much of a message the banner shows.", segW(pv, 3));
            segAt(b, pv, 3, g_cfg.notifPreview, 10);
            RECT c = row(L"Quiet Phone Link while a chat app is open", L"No banner for its copies while WhatsApp (etc.) is in front.", S(44));
            toggleAt(c, g_cfg.phoneLinkQuiet, 2);
            endCard();
            section(L"Per-app rules");
            beginCard();
            if (g_cfg.notifRules.empty()) row(L"No app rules yet", L"Right-click a notification (or the bell) to mute an app, or keep it to the bell only.", 0);
            for (size_t i = 0; i < g_cfg.notifRules.size() && i < 40; ++i) {
                std::wstring nm, what;
                RuleText(g_cfg.notifRules[i], nm, what);
                RECT r = row(nm.c_str(), what.c_str(), S(40));
                iconBtn({r.right - S(18) - S(30), (r.top + r.bottom) / 2 - S(14), r.right - S(18), (r.top + r.bottom) / 2 + S(14)}, L"×", 900 + (int)i, true);
            }
            endCard();
        } else if (g_tab == 2) {
            pageTitle(L"Launcher");
            section(L"File search");
            beginCard();
            for (size_t i = 0; i < g_folders.size() && i < 30; ++i) {
                RECT r = row(g_folders[i].c_str(), nullptr, S(40));
                iconBtn({r.right - S(18) - S(30), (r.top + r.bottom) / 2 - S(14), r.right - S(18), (r.top + r.bottom) / 2 + S(14)}, L"×", 100 + (int)i, true);
            }
            RECT add = row(L"Add a folder", L"Only these folders are searched, and they are kept up to date while mydock runs.", S(90));
            buttonAt(add, L"Add…", 3);
            endCard();
            section(L"Pinned apps");
            beginCard();
            if (g_cfg.launcherPins.empty()) row(L"Nothing pinned yet", L"In the launcher, press Tab on an app and choose Pin to start.", 0);
            for (size_t i = 0; i < g_cfg.launcherPins.size() && i < 12; ++i) {
                const std::wstring nm = PinName(g_cfg.launcherPins[i]);
                RECT r = row(nm.c_str(), nullptr, S(40));
                iconBtn({r.right - S(18) - S(30), (r.top + r.bottom) / 2 - S(14), r.right - S(18), (r.top + r.bottom) / 2 + S(14)}, L"×", 500 + (int)i, true);
            }
            endCard();
            section(L"Privacy");
            beginCard();
            row(L"Nothing about you is saved", L"What you open and type in the launcher is kept in memory only and is gone when mydock closes.", 0);
            endCard();
        } else if (g_tab == 3) {
            pageTitle(L"Slides");
            section(L"Order and visibility");
            beginCard();
            int n = 0;
            for (const auto& s : g_cfg.slides) if (ShownSlide(s.id)) ++n;
            int rowN = 0;
            for (size_t i = 0; i < g_cfg.slides.size(); ++i) {
                const auto& s = g_cfg.slides[i];
                if (!ShownSlide(s.id)) continue;
                RECT r = row(SlideTitle(s.id), nullptr, S(150));
                const int cy = (r.top + r.bottom) / 2;
                iconBtn({r.right - S(150), cy - S(14), r.right - S(120), cy + S(14)}, L"↑", 700 + (int)i, rowN > 0);
                iconBtn({r.right - S(114), cy - S(14), r.right - S(84), cy + S(14)}, L"↓", 800 + (int)i, rowN + 1 < n);
                toggleAt(r, s.enabled, 600 + (int)i);
                ++rowN;
            }
            endCard();
        } else if (g_tab == 4) {
            pageTitle(L"Music");
            section(L"Music slide");
            beginCard();
            static const wchar_t* mn[5] = {L"2 min", L"5 min", L"10 min", L"30 min", L"Never"};
            static const int mv[5] = {2, 5, 10, 30, 0};
            int sel = -1;
            for (int i = 0; i < 5; ++i) if (g_cfg.mediaStaleMin == mv[i]) sel = i;
            RECT a = row(L"Step aside after everything is paused for", L"The Music slide leaves the row until something plays again.", segW(mn, 5));
            segAt(a, mn, 5, sel, 20);
            endCard();
        } else if (g_tab == 5) {
            pageTitle(L"Game mode");
            section(L"What turning Game mode on does");
            beginCard();
            row(L"Silences the notch", L"No banners, sounds or glow while you play. Notifications are still collected in the list. Windows' own notifications are not changed.", 0);
            row(L"Keeps the PC awake", L"The screen and the PC will not go to sleep until Game mode is off.", 0);
            RECT a = row(L"Switches Windows to Best performance", L"Only while plugged in, never on battery. This is Windows' own Power mode setting, so the CPU can run faster and use more power. Turn it off here if you only want the quiet part.", S(44));
            toggleAt(a, g_cfg.gameBoost, 30);
            endCard();
            section(L"When you turn it off");
            beginCard();
            row(L"Everything goes back", L"Your Do Not Disturb, stay-awake and Windows power mode from before are restored. Nothing is changed for good and no power plan is created.", 0);
            endCard();
        } else if (g_tab == 6) {
            pageTitle(L"Hotkeys");
            section(L"Global shortcuts");
            beginCard();
            struct HK { const wchar_t* name; const wchar_t* desc; std::wstring* val; };
            const HK hk[5] = {
                {L"Open the launcher", L"Search apps, files, settings and answers from anywhere.", &g_cfg.launcherHotkey},
                {L"Mute / unmute the microphone", L"The same as tapping the mic dot on the notch.", &g_cfg.micMuteHotkey},
                {L"Hide / show the notch", L"Works while the notch is hidden too.", &g_cfg.hideHotkey},
                {L"Lyrics on / off", L"Shows or hides the lyrics under the song.", &g_cfg.lyricsHotkey},
                {L"Open the clipboard history", L"Jumps to the clipboard slide.", &g_cfg.clipboardHotkey}};
            for (int i = 0; i < 5; ++i) {
                RECT a = row(hk[i].name, hk[i].desc, S(170));
                buttonAt(a, g_cap == i ? L"Press keys\u2026" : hk[i].val->empty() ? L"Off" : hk[i].val->c_str(), 1000 + i);
            }
            endCard();
            section(L"How it works");
            beginCard();
            RECT rr = row(L"Click a shortcut, then press the keys you want", L"Use at least one of Ctrl, Alt, Shift or Win plus a key. Esc cancels, Backspace turns the shortcut off. If another app already uses a combination, Windows keeps it for that app and this one will not fire.", S(150));
            buttonAt(rr, L"Reset all", 1020);
            endCard();
        }
        if (draw) g_contentH = y + g_scroll + S(10);
        if (!draw) g_contentH = y + g_scroll + S(10);
    }
    SelectClipRgn(mem, nullptr);
    // thin scrollbar
    const int viewH = (int)rc.bottom;
    if (g_contentH > viewH) {
        const int trackH = viewH - S(16);
        const int thumbH = std::max(S(36), trackH * viewH / g_contentH);
        const int maxS = g_contentH - viewH;
        const int ty = S(8) + (trackH - thumbH) * std::clamp(g_scroll, 0, maxS) / std::max(1, maxS);
        Fill(mem, {rc.right - S(8), ty, rc.right - S(4), ty + thumbH}, Grey(70), S(2));
    }
    for (HFONT f : {fT, fH, fB, fS, fN, fI}) DeleteObject(f);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, obm);
    DeleteObject(bm);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

int HitAt(int x, int y) {
    POINT p{x, y};
    for (int i = 0; i < g_nHits; ++i) if (PtInRect(&g_hits[i].r, p)) return g_hits[i].id;
    return -1;
}

void ClampScroll(HWND h) {
    RECT rc;
    GetClientRect(h, &rc);
    g_scroll = std::clamp(g_scroll, 0, std::max(0, g_contentH - (int)rc.bottom));
}

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: Paint(h); return 0;
        case WM_MOUSEWHEEL: {
            g_scroll -= GET_WHEEL_DELTA_WPARAM(w) * S(60) / 120;
            ClampScroll(h);
            g_hot = -1;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_UPDATE_RESULT: {
            std::unique_ptr<std::wstring> tag((std::wstring*)l);
            if (w != 1 || !tag) g_updMsg = L"Could not reach GitHub. Check your connection and try again.";
            else if (IsNewerVersion(*tag)) { g_updNewer = true; g_updMsg = L"mydock " + *tag + L" is available."; }
            else g_updMsg = L"You're up to date.";
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED: {  // moved to a screen with another scale: follow it
            g_s = (float)HIWORD(w) / 96.f;
            const RECT* nr = (const RECT*)l;
            SetWindowPos(h, nullptr, nr->left, nr->top, nr->right - nr->left, nr->bottom - nr->top, SWP_NOZORDER | SWP_NOACTIVATE);
            ClampScroll(h);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_SIZE: ClampScroll(h); InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_MOUSEMOVE: {
            const int id = HitAt(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (id != g_hot) { g_hot = id; SetCursor(LoadCursorW(nullptr, id >= 0 ? IDC_HAND : IDC_ARROW)); InvalidateRect(h, nullptr, FALSE); }
            return 0;
        }
        case WM_SYSCHAR:
            if (g_cap >= 0) return 0;
            return DefWindowProcW(h, m, w, l);
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (g_cap < 0) return DefWindowProcW(h, m, w, l);
            const UINT vk = (UINT)w;
            if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0;  // wait for the real key
            std::wstring* slots[5] = {&g_cfg.launcherHotkey, &g_cfg.micMuteHotkey, &g_cfg.hideHotkey, &g_cfg.lyricsHotkey, &g_cfg.clipboardHotkey};
            if (vk == VK_ESCAPE) { g_cap = -1; InvalidateRect(h, nullptr, FALSE); return 0; }
            if (vk == VK_BACK || vk == VK_DELETE) { slots[g_cap]->clear(); g_cap = -1; Notify(); InvalidateRect(h, nullptr, FALSE); return 0; }
            std::wstring key;
            if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) key = std::wstring(1, (wchar_t)vk);
            else if (vk == VK_SPACE) key = L"Space";
            else if (vk >= VK_F1 && vk <= VK_F24) key = L"F" + std::to_wstring(vk - VK_F1 + 1);
            else return 0;  // not a key a shortcut can use: keep waiting
            std::wstring mods;
            if (GetKeyState(VK_CONTROL) & 0x8000) mods += L"Ctrl+";
            if (GetKeyState(VK_MENU) & 0x8000) mods += L"Alt+";
            if (GetKeyState(VK_SHIFT) & 0x8000) mods += L"Shift+";
            if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods += L"Win+";
            if (mods.empty()) return 0;  // a bare key would steal normal typing everywhere
            const std::wstring combo = mods + key;
            for (int i = 0; i < 5; ++i) if (i != g_cap && _wcsicmp(slots[i]->c_str(), combo.c_str()) == 0) slots[i]->clear();  // one owner per combination
            *slots[g_cap] = combo;
            g_cap = -1;
            Notify();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            const int id = HitAt(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            if (id >= 1000 && id < 1005) { g_cap = g_cap == id - 1000 ? -1 : id - 1000; InvalidateRect(h, nullptr, FALSE); return 0; }
            g_cap = -1;
            if (id == 1043) { g_tab = 6; g_scroll = 0; g_hot = -1; InvalidateRect(h, nullptr, FALSE); return 0; }
            if (id == 1044) { g_cfg.updateCheck = !g_cfg.updateCheck; NotifyFull(); InvalidateRect(h, nullptr, FALSE); return 0; }
            if (id == 1045) { g_updMsg = L"Checking\u2026"; g_updNewer = false; UpdateCheckAsync(h, WM_UPDATE_RESULT); InvalidateRect(h, nullptr, FALSE); return 0; }
            if (id == 1046) { ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL); return 0; }
            if (id >= 1041 && id <= 1042) {
                if (id == 1041) g_cfg.gameDormantMode = !g_cfg.gameDormantMode;
                else g_cfg.trayIcon = !g_cfg.trayIcon;
                NotifyFull();
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (id == 1020) {
                const Config d;
                g_cfg.launcherHotkey = d.launcherHotkey; g_cfg.micMuteHotkey = d.micMuteHotkey; g_cfg.hideHotkey = d.hideHotkey;
                g_cfg.lyricsHotkey = d.lyricsHotkey; g_cfg.clipboardHotkey = d.clipboardHotkey;
                Notify();
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            if (id >= 300 && id < 300 + kNav) { g_tab = id - 300; g_scroll = 0; g_hot = -1; InvalidateRect(h, nullptr, FALSE); return 0; }
            if (id == 1) g_cfg.notifListen = !g_cfg.notifListen;
            else if (id == 2) g_cfg.phoneLinkQuiet = !g_cfg.phoneLinkQuiet;
            else if (id >= 10 && id <= 12) g_cfg.notifPreview = id - 10;
            else if (id >= 20 && id <= 24) { static const int mv2[5] = {2, 5, 10, 30, 0}; g_cfg.mediaStaleMin = mv2[id - 20]; }
            else if (id == 30) g_cfg.gameBoost = !g_cfg.gameBoost;
            else if (id == 31) g_cfg.clock24h = !g_cfg.clock24h;
            else if (id == 33) g_cfg.expandOnHover = !g_cfg.expandOnHover;
            else if (id >= 34 && id <= 36) { static const int hd[3] = {150, 250, 450}; g_cfg.hoverDelayMs = hd[id - 34]; }
            else if (id == 32) g_cfg.idleClock = !g_cfg.idleClock;
            else if (id == 40) {
                const std::wstring p = Config::Path();
                const size_t sl = p.find_last_of(L'\\');
                ShellExecuteW(h, L"open", (sl == std::wstring::npos ? p : p.substr(0, sl)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            }
            else if (id == 3) { AddFolder(h); InvalidateRect(h, nullptr, FALSE); return 0; }
            else if (id >= 100 && id < 100 + (int)g_folders.size()) { g_folders.erase(g_folders.begin() + (id - 100)); FoldersChanged(h); InvalidateRect(h, nullptr, FALSE); return 0; }
            else if (id >= 500 && id < 500 + (int)g_cfg.launcherPins.size()) g_cfg.launcherPins.erase(g_cfg.launcherPins.begin() + (id - 500));
            else if (id >= 600 && id < 600 + (int)g_cfg.slides.size()) g_cfg.slides[(size_t)(id - 600)].enabled = !g_cfg.slides[(size_t)(id - 600)].enabled;
            else if (id >= 700 && id < 900) {  // move a slide past the next visible one (up = earlier)
                const int i = id >= 800 ? id - 800 : id - 700, dir = id >= 800 ? 1 : -1;
                int j = i + dir;
                while (j >= 0 && j < (int)g_cfg.slides.size() && !ShownSlide(g_cfg.slides[(size_t)j].id)) j += dir;
                if (j < 0 || j >= (int)g_cfg.slides.size()) return 0;
                std::swap(g_cfg.slides[(size_t)i], g_cfg.slides[(size_t)j]);
            }
            else if (id >= 900 && id < 900 + (int)g_cfg.notifRules.size()) g_cfg.notifRules.erase(g_cfg.notifRules.begin() + (id - 900));
            else return 0;
            Notify();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(h, m, w, l);
    }
}

}  // namespace

bool StartedByVisualStudio() {  // Visual Studio starts every project exe on F5: stay closed there (settings opens from the tray)
    const DWORD me = GetCurrentProcessId();
    DWORD parent = 0;
    bool vs = false;
    if (HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{sizeof(e)};
        for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) if (e.th32ProcessID == me) parent = e.th32ParentProcessID;
        for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) if (e.th32ProcessID == parent) vs = _wcsicmp(e.szExeFile, L"devenv.exe") == 0;
        CloseHandle(snap);
    }
    return vs;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    {   // one settings window only: a second launch just brings the first one forward
        HANDLE once = CreateMutexW(nullptr, TRUE, L"Local\\MyDockControlSingle");
        if (once && GetLastError() == ERROR_ALREADY_EXISTS) {
            if (HWND o = FindWindowW(L"MyDockControl", nullptr)) {
                if (IsIconic(o)) ShowWindow(o, SW_RESTORE);
                SetForegroundWindow(o);
            }
            return 0;
        }
    }
    if (StartedByVisualStudio()) return 0;
    g_cfg.Load();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_folders = g_cfg.EffectiveSearchFolders();
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(100));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(100), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.lpszClassName = L"MyDockControl";
    RegisterClassExW(&wc);
    // size the window for the monitor it opens on (125 % / 150 % screens), and never taller or wider than that screen's work area
    const POINT cur = [] { POINT pt{}; GetCursorPos(&pt); return pt; }();
    const HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
    g_s = (float)dpiX / 96.f;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT wa = mi.rcWork;
    RECT r{0, 0, S(780), S(580)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpiX);
    const int ww = std::min<int>(r.right - r.left, (wa.right - wa.left) - S(24));
    const int wh = std::min<int>(r.bottom - r.top, (wa.bottom - wa.top) - S(24));
    const int wx = wa.left + ((wa.right - wa.left) - ww) / 2, wy = wa.top + ((wa.bottom - wa.top) - wh) / 2;
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"mydock settings", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             wx, wy, ww, wh, nullptr, nullptr, inst, nullptr);
    if (!w) return 1;
    {   // dark title bar (Windows 11)
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(w, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    }
    ShowWindow(w, SW_SHOW);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
