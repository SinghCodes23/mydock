#include "PopupMenu.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

namespace mydock {
namespace {
using Microsoft::WRL::ComPtr;

constexpr wchar_t kPopupClass[] = L"MyDockPopupMenu";
constexpr UINT_PTR kFadeTimer = 1;

struct Popup {
    std::vector<PopupItem> items;
    std::vector<float> top, height;  // per item, in px
    float s = 1.f;                   // DPI scale
    int w = 0, h = 0;                // px
    int hot = -1;
    UINT result = 0;
    bool done = false;
    int alpha = 0;
    HWND wnd = nullptr;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> dw;
    ComPtr<IDWriteTextFormat> fmt;
};

Popup* g_popup = nullptr;  // one menu at a time (modal)
HHOOK g_kbd = nullptr;
HHOOK g_mouse = nullptr;

bool Selectable(const PopupItem& it) { return !it.sep && it.enabled; }

int Step(const Popup& p, int from, int dir) {
    const int n = (int)p.items.size();
    for (int k = 1; k <= n; ++k) {
        const int i = ((from + dir * k) % n + n) % n;
        if (Selectable(p.items[(size_t)i])) return i;
    }
    return from;
}

void Paint(Popup& p) {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = p.w;
    bi.bmiHeader.biHeight = -p.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, dib);
    {
        ComPtr<ID2D1DCRenderTarget> rt;
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
        const RECT rc{0, 0, p.w, p.h};
        if (SUCCEEDED(p.d2d->CreateDCRenderTarget(&props, &rt)) && SUCCEEDED(rt->BindDC(mem, &rc))) {
            ComPtr<ID2D1SolidColorBrush> br;
            rt->CreateSolidColorBrush(D2D1::ColorF(0.f, 0.f, 0.f), &br);
            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            const float s = p.s;
            br->SetColor(D2D1::ColorF(10.f / 255.f, 10.f / 255.f, 11.f / 255.f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.f, 0.f, (float)p.w, (float)p.h), 8.f * s, 8.f * s), br.Get());
            for (size_t i = 0; i < p.items.size(); ++i) {
                const PopupItem& it = p.items[i];
                const float y0 = p.top[i], y1 = p.top[i] + p.height[i];
                if (it.sep) {
                    br->SetColor(D2D1::ColorF(1.f, 1.f, 1.f, 0.10f));
                    rt->DrawLine(D2D1::Point2F(12.f * s, (y0 + y1) * 0.5f), D2D1::Point2F((float)p.w - 12.f * s, (y0 + y1) * 0.5f), br.Get(), 1.f);
                    continue;
                }
                if ((int)i == p.hot && it.enabled) {
                    br->SetColor(D2D1::ColorF(1.f, 1.f, 1.f, 0.10f));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(5.f * s, y0, (float)p.w - 5.f * s, y1), 6.f * s, 6.f * s), br.Get());
                }
                const float a = it.enabled ? 0.94f : 0.38f;
                br->SetColor(D2D1::ColorF(1.f, 1.f, 1.f, a));
                if (it.checked) {
                    const float cx = 20.f * s, cy = (y0 + y1) * 0.5f;
                    rt->DrawLine(D2D1::Point2F(cx - 4.f * s, cy), D2D1::Point2F(cx - 1.f * s, cy + 3.f * s), br.Get(), 1.6f * s);
                    rt->DrawLine(D2D1::Point2F(cx - 1.f * s, cy + 3.f * s), D2D1::Point2F(cx + 5.f * s, cy - 4.f * s), br.Get(), 1.6f * s);
                }
                rt->DrawText(it.text.c_str(), (UINT32)it.text.size(), p.fmt.Get(), D2D1::RectF(38.f * s, y0, (float)p.w - 14.f * s, y1), br.Get(),
                             D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            rt->EndDraw();
        }
    }
    POINT pos{};
    RECT wr{};
    GetWindowRect(p.wnd, &wr);
    pos.x = wr.left;
    pos.y = wr.top;
    POINT src{0, 0};
    SIZE sz{p.w, p.h};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)std::clamp(p.alpha, 0, 255), AC_SRC_ALPHA};
    UpdateLayeredWindow(p.wnd, screen, &pos, &sz, mem, &src, 0, &bf, ULW_ALPHA);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}

int HitItem(const Popup& p, int x, int y) {
    if (x < 0 || x >= p.w || y < 0 || y >= p.h) return -1;
    for (size_t i = 0; i < p.items.size(); ++i)
        if ((float)y >= p.top[i] && (float)y < p.top[i] + p.height[i]) return (int)i;
    return -1;
}

LRESULT CALLBACK PopupProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Popup* p = g_popup;
    if (!p) return DefWindowProcW(h, m, w, l);
    switch (m) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            const int i = HitItem(*p, (short)LOWORD(l), (short)HIWORD(l));
            const int nh = (i >= 0 && Selectable(p->items[(size_t)i])) ? i : -1;
            if (nh != p->hot) { p->hot = nh; Paint(*p); }
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            const int i = HitItem(*p, (short)LOWORD(l), (short)HIWORD(l));
            if (i < 0) p->done = true;  // click outside closes the menu (and is swallowed, like the native one)
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP: {
            const int i = HitItem(*p, (short)LOWORD(l), (short)HIWORD(l));
            if (i >= 0 && Selectable(p->items[(size_t)i])) {
                p->result = p->items[(size_t)i].id;
                p->done = true;
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if ((HWND)l != h) p->done = true;
            return 0;
        case WM_TIMER:
            if (w == kFadeTimer) {
                p->alpha = std::min(255, p->alpha + 64);
                Paint(*p);
                if (p->alpha >= 255) KillTimer(h, kFadeTimer);
            }
            return 0;
        case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, w, l);
}

// A click anywhere outside the menu closes it, even when the mouse is over another program (mouse capture alone does not
// reach windows of other threads, for example the taskbar when the menu was opened from the tray icon).
LRESULT CALLBACK MouseProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && g_popup && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN || w == WM_NCLBUTTONDOWN)) {
        const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(l);
        RECT r{};
        if (g_popup->wnd && GetWindowRect(g_popup->wnd, &r) && !PtInRect(&r, m->pt)) g_popup->done = true;  // the click itself still goes through
    }
    return CallNextHookEx(nullptr, code, w, l);
}

LRESULT CALLBACK KbdProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && g_popup && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN)) {
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(l);
        Popup& p = *g_popup;
        switch (k->vkCode) {
            case VK_ESCAPE: p.done = true; return 1;
            case VK_DOWN: p.hot = Step(p, p.hot < 0 ? -1 : p.hot, 1); Paint(p); return 1;
            case VK_UP: p.hot = Step(p, p.hot < 0 ? 0 : p.hot, -1); Paint(p); return 1;
            case VK_RETURN:
                if (p.hot >= 0 && Selectable(p.items[(size_t)p.hot])) p.result = p.items[(size_t)p.hot].id;
                p.done = true;
                return 1;
            default: break;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}
}  // namespace

UINT ShowPopupMenu(HWND owner, POINT pt, const std::vector<PopupItem>& items, float s) {
    if (items.empty() || g_popup) return 0;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = PopupProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kPopupClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    Popup p;
    p.items = items;
    p.s = s;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, p.d2d.GetAddressOf())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(p.dw.GetAddressOf()))) ||
        FAILED(p.dw->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.5f * s,
                                       L"en-us", &p.fmt)))
        return 0;
    p.fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    p.fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    float maxText = 0.f, y = 5.f * s;
    for (const PopupItem& it : p.items) {
        p.top.push_back(y);
        const float hh = it.sep ? 9.f * s : 30.f * s;
        p.height.push_back(hh);
        y += hh;
        if (it.sep) continue;
        ComPtr<IDWriteTextLayout> lay;
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(p.dw->CreateTextLayout(it.text.c_str(), (UINT32)it.text.size(), p.fmt.Get(), 1000.f, 40.f, &lay)) && SUCCEEDED(lay->GetMetrics(&tm)))
            maxText = std::max(maxText, tm.widthIncludingTrailingWhitespace);
    }
    p.w = (int)std::ceil(std::max(170.f * s, 38.f * s + maxText + 22.f * s));
    p.h = (int)std::ceil(y + 5.f * s);

    // keep the menu on the screen it opens on: flip left / up when it would run out
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    int x = pt.x, yy = pt.y;
    if (x + p.w > mi.rcWork.right) x = std::max<int>(mi.rcWork.left, pt.x - p.w);
    if (yy + p.h > mi.rcWork.bottom) yy = std::max<int>(mi.rcWork.top, pt.y - p.h);

    g_popup = &p;
    p.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kPopupClass, L"", WS_POPUP, x, yy, p.w, p.h, owner, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    if (!p.wnd) { g_popup = nullptr; return 0; }
    p.alpha = 90;
    Paint(p);
    ShowWindow(p.wnd, SW_SHOWNOACTIVATE);
    SetCapture(p.wnd);
    SetTimer(p.wnd, kFadeTimer, 16, nullptr);
    g_kbd = SetWindowsHookExW(WH_KEYBOARD_LL, KbdProc, GetModuleHandleW(nullptr), 0);
    g_mouse = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);

    MSG msg;
    while (!p.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (!p.done) PostQuitMessage(0);  // WM_QUIT arrived while the menu was open: pass it on
    if (g_kbd) UnhookWindowsHookEx(g_kbd);
    g_kbd = nullptr;
    if (g_mouse) UnhookWindowsHookEx(g_mouse);
    g_mouse = nullptr;
    if (GetCapture() == p.wnd) ReleaseCapture();
    DestroyWindow(p.wnd);
    g_popup = nullptr;
    return p.result;
}

}  // namespace mydock
