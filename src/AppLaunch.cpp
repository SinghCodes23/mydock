#include "AppLaunch.h"

#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>

namespace mydock {
namespace {
using Microsoft::WRL::ComPtr;

bool IsShellUri(const std::wstring& t) { return t.rfind(L"shell:", 0) == 0; }

bool EqNoCase(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) { return towlower(x) == towlower(y); });
}

struct FindCtx {
    const std::wstring* exe;
    HWND found;
};

BOOL CALLBACK EnumProc(HWND h, LPARAM l) {
    auto* c = reinterpret_cast<FindCtx*>(l);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || GetWindowTextLengthW(h) == 0) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return TRUE;
    wchar_t buf[MAX_PATH * 2];
    DWORD n = (DWORD)(sizeof(buf) / sizeof(buf[0]));
    const bool ok = QueryFullProcessImageNameW(p, 0, buf, &n) != 0;
    CloseHandle(p);
    if (ok && EqNoCase(buf, *c->exe)) {
        c->found = h;
        return FALSE;
    }
    return TRUE;
}
}  // namespace

bool LoadAppIcon(const std::wstring& target, int px, std::vector<uint32_t>& out) {
    out.assign((size_t)px * px, 0);
    SHFILEINFOW sfi{};
    bool got = false;
    if (IsShellUri(target)) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHParseDisplayName(target.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
            got = SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi), SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON) != 0;
            CoTaskMemFree(pidl);
        }
    } else {
        got = SHGetFileInfoW(target.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) != 0;
    }
    if (!got || !sfi.hIcon) return false;

    ComPtr<IWICImagingFactory> f;
    ComPtr<IWICBitmap> bmp;
    const bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
                    SUCCEEDED(f->CreateBitmapFromHICON(sfi.hIcon, &bmp));
    DestroyIcon(sfi.hIcon);
    if (!ok) return false;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(bmp.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;
    ComPtr<IWICBitmapScaler> sc;
    if (FAILED(f->CreateBitmapScaler(&sc)) || FAILED(sc->Initialize(conv.Get(), (UINT)px, (UINT)px, WICBitmapInterpolationModeFant)))
        return false;
    return SUCCEEDED(sc->CopyPixels(nullptr, (UINT)px * 4, (UINT)(out.size() * 4), reinterpret_cast<BYTE*>(out.data())));
}

void ActivateApp(const std::wstring& target) {
    if (target.empty()) return;
    if (!IsShellUri(target)) {
        FindCtx c{&target, nullptr};
        EnumWindows(EnumProc, reinterpret_cast<LPARAM>(&c));
        if (c.found) {
            if (IsIconic(c.found)) ShowWindow(c.found, SW_RESTORE);
            // Windows refuses SetForegroundWindow from a process that is not in the foreground, and the notch
            // never takes focus. Borrow the foreground thread's input state for a moment (the standard workaround).
            const HWND fg = GetForegroundWindow();
            const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
            const bool attached = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
            AllowSetForegroundWindow(ASFW_ANY);
            BringWindowToTop(c.found);
            if (!SetForegroundWindow(c.found)) {  // last resort: a synthetic Alt press unlocks the foreground
                keybd_event(VK_MENU, 0, 0, 0);
                keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
                SetForegroundWindow(c.found);
            }
            if (attached) AttachThreadInput(me, fgThread, FALSE);
            return;
        }
    }
    ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);  // Store apps focus themselves when running
}

}  // namespace mydock
