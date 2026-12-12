#include "AppLaunch.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <propsys.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>

namespace mydock {
namespace {
using Microsoft::WRL::ComPtr;

// System.Link.TargetParsingPath (the exe a Start-menu shortcut points to)
const PROPERTYKEY kKeyLinkTarget = {{0xB9B4B3FC, 0x2B51, 0x4A42, {0xB5, 0xD8, 0x32, 0x41, 0x46, 0xAF, 0xCF, 0x25}}, 2};

bool IsShellUri(const std::wstring& t) { return t.rfind(L"shell:", 0) == 0; }

bool EqNoCase(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) { return towlower(x) == towlower(y); });
}

struct FindCtx {
    const std::wstring* exe;
    HWND found;
    IVirtualDesktopManager* vdm;  // only windows on the virtual desktop you are looking at count
    const std::wstring* aumid;    // Store / packaged apps are recognised by their app id instead of their exe
};

BOOL CALLBACK EnumProc(HWND h, LPARAM l) {
    auto* c = reinterpret_cast<FindCtx*>(l);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || GetWindowTextLengthW(h) == 0) return TRUE;
    if (c->vdm) {
        BOOL here = TRUE;
        if (SUCCEEDED(c->vdm->IsWindowOnCurrentVirtualDesktop(h, &here)) && !here) return TRUE;
    }
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    if (c->aumid && !c->aumid->empty()) {
        ComPtr<IPropertyStore> ps;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&ps)))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal && EqNoCase(pv.pwszVal, *c->aumid)) {
                PropVariantClear(&pv);
                c->found = h;
                return FALSE;
            }
            PropVariantClear(&pv);
        }
    }
    if (!c->exe || c->exe->empty()) return TRUE;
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

// A file's preview picture (photo, video frame, document page), or its icon when it has none; 32x32 premultiplied BGRA, centre-cropped.
bool LoadThumb(const std::wstring& path, int px, std::vector<uint32_t>& out) {
    out.assign((size_t)px * px, 0);
    ComPtr<IShellItemImageFactory> fac;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&fac)))) return false;
    HBITMAP hb = nullptr;
    if (FAILED(fac->GetImage(SIZE{px * 2, px * 2}, SIIGBF_BIGGERSIZEOK, &hb)) || !hb) return false;
    ComPtr<IWICImagingFactory> f;
    ComPtr<IWICBitmap> bmp;
    const bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
                    SUCCEEDED(f->CreateBitmapFromHBITMAP(hb, nullptr, WICBitmapUsePremultipliedAlpha, &bmp));
    DeleteObject(hb);
    if (!ok) return false;
    UINT w = 0, h = 0;
    bmp->GetSize(&w, &h);
    if (!w || !h) return false;
    const UINT side = std::min(w, h);  // centre square
    WICRect crop{(INT)((w - side) / 2), (INT)((h - side) / 2), (INT)side, (INT)side};
    ComPtr<IWICBitmapClipper> clip;
    ComPtr<IWICBitmapScaler> sc;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreateBitmapClipper(&clip)) || FAILED(clip->Initialize(bmp.Get(), &crop))) return false;
    if (FAILED(f->CreateBitmapScaler(&sc)) || FAILED(sc->Initialize(clip.Get(), (UINT)px, (UINT)px, WICBitmapInterpolationModeFant))) return false;
    if (FAILED(f->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(sc.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;
    return SUCCEEDED(conv->CopyPixels(nullptr, (UINT)px * 4, (UINT)(out.size() * 4), reinterpret_cast<BYTE*>(out.data())));
}

// Follows a .lnk (the Recent folder holds shortcuts) to the real file; other paths come back unchanged.
std::wstring ResolveShortcut(const std::wstring& path) {
    if (path.size() < 5 || _wcsicmp(path.c_str() + path.size() - 4, L".lnk") != 0) return path;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> pf;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || FAILED(link.As(&pf)) ||
        FAILED(pf->Load(path.c_str(), STGM_READ)))
        return path;
    wchar_t buf[MAX_PATH]{};
    if (FAILED(link->Resolve(nullptr, SLR_NO_UI | SLR_NOSEARCH)) || FAILED(link->GetPath(buf, MAX_PATH, nullptr, SLGP_RAWPATH)) || !buf[0]) return path;
    return buf;
}

void ActivateApp(const std::wstring& target, bool newWindow) {
    if (target.empty()) return;
    if (!newWindow) {
        // Already open on this virtual desktop: bring it up. Open only on another desktop: start it here.
        std::wstring exe, aumid;
        if (IsShellUri(target)) {
            const size_t bs = target.find(L'\\');
            if (bs != std::wstring::npos) aumid = target.substr(bs + 1);
            ComPtr<IShellItem2> si;
            if (SUCCEEDED(SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&si)))) {
                PWSTR s = nullptr;
                if (SUCCEEDED(si->GetString(kKeyLinkTarget, &s)) && s) { exe = s; CoTaskMemFree(s); }
            }
        } else {
            exe = target;
        }
        if (!exe.empty() || !aumid.empty()) {
            ComPtr<IVirtualDesktopManager> vdm;
            CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&vdm));
            FindCtx c{&exe, nullptr, vdm.Get(), &aumid};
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
    }
    ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

}  // namespace mydock
