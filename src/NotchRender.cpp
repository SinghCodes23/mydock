#include "NotchRender.h"

#include <d2d1_1helper.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>

namespace mydock {
using namespace layout;

namespace {
inline bool id0IsShelf(const std::vector<std::wstring>* ids, int i) { return ids && i >= 0 && i < (int)ids->size() && (*ids)[i] == L"clipboard"; }
D2D1_COLOR_F White(float a) { return D2D1::ColorF(1.f, 1.f, 1.f, a); }
float Clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
}  // namespace

// ------------------------------------------------------------------ setup
bool Renderer::Init(HWND hwnd, int dpiInt) {
    Release();
    dpi_ = (float)dpiInt;
    const float scale = dpi_ / 96.f;
    const UINT pxW = (UINT)std::lround(kWinW * scale);
    const UINT pxH = (UINT)std::lround(kWinH * scale);

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                   &d3d_, nullptr, nullptr);
    if (FAILED(hr))
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                               nullptr, 0, D3D11_SDK_VERSION, &d3d_, nullptr, nullptr);
    if (FAILED(hr)) { Release(); return false; }

    Ptr<IDXGIDevice> dxgiDev;
    Ptr<IDXGIAdapter> adapter;
    Ptr<IDXGIFactory2> factory;
    if (FAILED(d3d_.As(&dxgiDev)) || FAILED(dxgiDev->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) { Release(); return false; }

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = pxW;
    sd.Height = pxH;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(factory->CreateSwapChainForComposition(d3d_.Get(), &sd, nullptr, &swap_))) { Release(); return false; }

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&d2dFactory_))) ||
        FAILED(d2dFactory_->CreateDevice(dxgiDev.Get(), &d2dDevice_)) ||
        FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_))) { Release(); return false; }
    dc_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    // DirectComposition: swap chain -> visual -> window target (no GDI redirection bitmap).
    if (FAILED(DCompositionCreateDevice3(dxgiDev.Get(), IID_PPV_ARGS(&dcomp_))) ||
        FAILED(dcomp_->CreateTargetForHwnd(hwnd, TRUE, &target_)) ||
        FAILED(dcomp_->CreateVisual(&visual_)) ||
        FAILED(visual_->SetContent(swap_.Get())) ||
        FAILED(target_->SetRoot(visual_.Get()))) { Release(); return false; }
    // Whole-pill opacity (browser dimming / fullscreen hiding) without repainting.
    if (SUCCEEDED(dcomp_->CreateEffectGroup(&effect_))) {
        effect_->SetOpacity(opacity_);
        visual_->SetEffect(effect_.Get());
    }
    dcomp_->Commit();

    // Text.
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dw_.GetAddressOf())))) { Release(); return false; }
    fLabel_.Attach(MakeFormat(13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fIdleL_.Attach(MakeFormat(10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true));
    fIdleT_.Attach(MakeFormat(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true));
    fIdleA_.Attach(MakeFormat(10.f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true));
    fLyric_.Attach(MakeFormat(13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, false));
    fMedT_.Attach(MakeFormat(14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true));
    fClock_.Attach(MakeFormat(38.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fTitle_.Attach(MakeFormat(17.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fSmall_.Attach(MakeFormat(11.f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fRow_.Attach(MakeFormat(12.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING, true));
    fHdr_.Attach(MakeFormat(12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, false));
    fBtn_.Attach(MakeFormat(11.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fTile_.Attach(MakeFormat(11.f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, true));
    if (!fLabel_ || !fIdleL_ || !fIdleT_ || !fIdleA_ || !fLyric_ || !fMedT_ || !fClock_ || !fTitle_ || !fSmall_ || !fRow_ || !fHdr_ || !fBtn_ || !fTile_) { Release(); return false; }

    if (FAILED(dc_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush_))) { Release(); return false; }

    // 64x64 faint white noise (16 KB), tiled over the pill so it reads on any wallpaper.
    {
        UINT32 px[64 * 64];
        UINT32 seed = 0x9E3779B9u;
        for (auto& p : px) {
            seed = seed * 1664525u + 1013904223u;
            UINT32 a = (seed >> 24) % 7;          // alpha 0..6 / 255
            p = (a << 24) | (a << 16) | (a << 8) | a;  // premultiplied white
        }
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
        if (SUCCEEDED(dc_->CreateBitmap(D2D1::SizeU(64, 64), px, 64 * 4, &bp, &noise_))) {
            D2D1_BITMAP_BRUSH_PROPERTIES1 bbp = D2D1::BitmapBrushProperties1(
                D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_INTERPOLATION_MODE_LINEAR);
            dc_->CreateBitmapBrush(noise_.Get(), bbp, &noiseBrush_);
        }
    }
    return true;
}

IDWriteTextFormat* Renderer::MakeFormat(float size, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT a, bool ellipsis) {
    IDWriteTextFormat* f = nullptr;
    if (FAILED(dw_->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f)))
        return nullptr;
    f->SetTextAlignment(a);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (ellipsis) {
        if (!ellipsis_) dw_->CreateEllipsisTrimmingSign(f, &ellipsis_);
        DWRITE_TRIMMING t{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        f->SetTrimming(&t, ellipsis_.Get());
    }
    return f;
}

void Renderer::Release() {
    if (dc_) dc_->SetTarget(nullptr);
    noiseBrush_.Reset(); noise_.Reset(); glowBrush_.Reset(); spotBrush_.Reset(); fadeBrush_.Reset(); clipThumbs_.clear(); for (auto& d : dashStyle_) d.Reset(); brush_.Reset();
    clockDigitW_ = clockColonW_ = bigDigitW_ = bigColonW_ = 0.f;
    icons_.clear();
    appIcons_.clear();
    for (auto& g : iconGeo_) g.Reset();
    iconStroke_.Reset();
    artBrush_.Reset(); artBmp_.Reset(); oldArtBrush_.Reset(); artGen_ = 0xFFFFFFFFu; oldArtW_ = artWCur_ = 0;
    fLabel_.Reset(); fIdleL_.Reset(); fIdleT_.Reset(); fIdleA_.Reset(); fLyric_.Reset(); fMedT_.Reset(); fClock_.Reset(); fTitle_.Reset(); fSmall_.Reset(); fRow_.Reset(); fHdr_.Reset(); fBtn_.Reset(); fTile_.Reset();
    ellipsis_.Reset(); dw_.Reset();
    effect_.Reset(); visual_.Reset(); target_.Reset(); dcomp_.Reset();
    pillGeo_.Reset(); dc_.Reset(); d2dDevice_.Reset(); d2dFactory_.Reset();
    swap_.Reset(); d3d_.Reset();
}

void Renderer::SetOpacity(float o) {
    o = Clamp01(o);
    if (std::fabs(o - opacity_) < 0.002f) return;
    opacity_ = o;
    if (effect_ && dcomp_) {
        effect_->SetOpacity(opacity_);
        dcomp_->Commit();
    }
}

// ------------------------------------------------------------------ frame
bool Renderer::Render(const Scene& s) {
    if (!swap_) return false;

    Ptr<IDXGISurface> surf;
    Ptr<ID2D1Bitmap1> bmp;
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&surf)))) { Release(); return false; }
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi_, dpi_);
    if (FAILED(dc_->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &bmp))) { Release(); return false; }

    dc_->SetTarget(bmp.Get());
    dc_->SetDpi(dpi_, dpi_);  // 1 DIP = dpi/96 pixels: without this, on a 125 % / 150 % screen the pill drew at 100 % size inside the bigger window
    dc_->BeginDraw();
    dc_->Clear(D2D1::ColorF(0, 0, 0, 0));
    Draw(s);
    HRESULT hr = dc_->EndDraw();
    dc_->SetTarget(nullptr);
    if (FAILED(hr)) { Release(); return false; }  // D2DERR_RECREATE_TARGET and friends

    hr = swap_->Present(0, 0);  // the window's frame pump (DwmFlush) paces frames, so Present must not block a second time
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) { Release(); return false; }
    return true;
}

void Renderer::Text(const wchar_t* t, UINT32 n, IDWriteTextFormat* f, const D2D1_RECT_F& r, D2D1_COLOR_F c) {
    brush_->SetColor(c);
    dc_->DrawText(t, n, f, r, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Renderer::Draw(const Scene& s) {
    // The thin browser pill is a plain black pill with a light along its bottom edge. The same drawing also covers the first
    // moments of opening (and the last of closing): music, clock and icons only fade in once the pill is tall enough to hold
    // them, so a half-grown pill never flashes a squashed music slide.
    constexpr float kPlainBelow = 12.f, kContentFull = 27.f;
    if (s.micro || s.pillH < kPlainBelow) {
        const float mh = std::max(s.pillH, 2.f), mw = s.pillW;
        const float mx0 = (kWinW - mw) * 0.5f, mr = std::min(mh, 6.f);
        brush_->SetColor(D2D1::ColorF(0.039f, 0.039f, 0.043f, 1.f));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(mx0, -mr, mx0 + mw, mh), mr, mr), brush_.Get());
        DrawSliverGlow(s, mx0, mw, mh, mr, 1.f);
        return;
    }
    const float contentK = Clamp01((s.pillH - kPlainBelow) / (kContentFull - kPlainBelow));  // 0 = still a sliver, 1 = full pill
    bool contentLayer = false;
    const float h = s.pillH;
    const float w = s.pillW;
    const float pxScale = dpi_ / 96.f;
    const float rawX0 = (kWinW - w) * 0.5f;
    // At rest the pill sits on a whole device pixel (crisp); while it is still moving it is left alone, so nothing ever steps or shivers.
    const float x0 = std::fabs(w - std::round(w)) < 0.02f ? std::round(rawX0 * pxScale) / pxScale : rawX0;
    const float r = std::min(15.f + 9.f * Clamp01(s.progress), h);

    // Pill: the rect starts above the window so the top corners are clipped -> flush with the
    // screen edge, only the bottom corners are rounded (notch look).
    D2D1_ROUNDED_RECT rr{D2D1::RectF(x0, -r, x0 + w, h), r, r};
    brush_->SetColor(D2D1::ColorF(0.039f, 0.039f, 0.043f, 1.f));  // matte black
    dc_->FillRoundedRectangle(rr, brush_.Get());

    // While the launcher is up the window region is wider than the pill (for the underglow): keep slide content inside the pill.
    const bool pillClip = s.launchA > 0.004f;
    if (pillClip) {
        dc_->SetTransform(D2D1::Matrix3x2F::Identity());
        dc_->PushAxisAlignedClip(D2D1::RectF(x0, 0.f, x0 + w, h), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    if (noiseBrush_) {
        noiseBrush_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0));
        dc_->FillRoundedRectangle(rr, noiseBrush_.Get());
    }

    // Notification light: a soft warm glow from the top-right corner (where the bell sits). Filling the pill
    // itself with the gradient clips it to the pill shape for free.
    if (s.glow > 0.003f && EnsureGlow()) {
        const float cardG = s.logo ? Clamp01(s.bannerP) : 0.f;  // on the notification card the light sits behind the bell and is stronger (the card is taller and darker)
        const float gr = ((44.f + 34.f * Clamp01(s.progress)) * (1.f + 0.08f * (float)std::min(std::max(s.unread - 1, 0), 4))) * (1.f - cardG) + 92.f * cardG;
        const float gcx = x0 + w - 16.f - 8.f * cardG, gcy = 2.f + (21.f - 2.f) * cardG;
        const float gop = std::min(1.f, s.glow * (1.f + 0.6f * cardG));
        if (s.accA > 0.01f && s.mediaOn) {  // music playing: the notification light takes the album's colour (mixed from the orange as it fades in)
            const float m = Clamp01(s.accA);
            const float c[3] = {1.f + (s.acc[0] - 1.f) * m, 0.54f + (s.acc[1] - 0.54f) * m, 0.17f + (s.acc[2] - 0.17f) * m};
            const D2D1_GRADIENT_STOP st[3] = {{0.f, D2D1::ColorF(c[0], c[1], c[2], 1.f)}, {0.45f, D2D1::ColorF(c[0], c[1], c[2], 0.4f)},
                                              {1.f, D2D1::ColorF(c[0], c[1], c[2], 0.f)}};
            Ptr<ID2D1GradientStopCollection> coll;
            Ptr<ID2D1RadialGradientBrush> tb;
            if (SUCCEEDED(dc_->CreateGradientStopCollection(st, 3, &coll)) &&
                SUCCEEDED(dc_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(gcx, gcy), D2D1::Point2F(0.f, 0.f), gr, gr),
                                                         coll.Get(), &tb))) {
                tb->SetOpacity(gop);
                dc_->FillRoundedRectangle(rr, tb.Get());
            }
        } else {
            glowBrush_->SetCenter(D2D1::Point2F(gcx, gcy));
            glowBrush_->SetRadiusX(gr);
            glowBrush_->SetRadiusY(gr);
            glowBrush_->SetOpacity(gop);
            dc_->FillRoundedRectangle(rr, glowBrush_.Get());
        }
    }

    // 1px inner specular border (rgba 255,255,255,0.12), brighter while a file drag is over us.
    D2D1_ROUNDED_RECT inner{D2D1::RectF(x0 + 0.5f, -r, x0 + w - 0.5f, h - 0.5f), r - 0.5f, r - 0.5f};
    brush_->SetColor(White(s.dragHot ? 0.38f : 0.12f));
    dc_->DrawRoundedRectangle(inner, brush_.Get(), 1.f);

    if (contentK < 0.999f) {  // leaving / entering the sliver: its light hands over to the pill's own content
        dc_->SetTransform(D2D1::Matrix3x2F::Identity());
        DrawSliverGlow(s, x0, w, h, r, 1.f - contentK);
        Ptr<ID2D1RoundedRectangleGeometry> own;
        if (d2dFactory_ && SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(rr, &own)))
            dc_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), own.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                                   contentK * contentK * (3.f - 2.f * contentK)), nullptr);  // smoothstep
        else
            dc_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), contentK), nullptr);
        contentLayer = true;
    }
    // Content is laid out in pill-local coordinates.
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0));
    pillGeo_.Reset();  // soft lights are clipped to the pill's own outline so none can spill past the rounded corners
    if (d2dFactory_) d2dFactory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(D2D1::RectF(0.f, -r, w, h), r, r), &pillGeo_);

    // Do Not Disturb: a small orange ball with its own soft glow under it.
    auto ball = [&](float bx, float by, float a) {
        if (EnsureGlow()) {
            glowBrush_->SetCenter(D2D1::Point2F(bx, by));
            glowBrush_->SetRadiusX(9.f);
            glowBrush_->SetRadiusY(9.f);
            glowBrush_->SetOpacity(0.55f * a);
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, by), 9.f, 9.f), glowBrush_.Get());
        }
        brush_->SetColor(D2D1::ColorF(1.f, 0.54f, 0.17f, a));
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx, by), 2.8f, 2.8f), brush_.Get());
    };
    const bool showBell = s.unread > 0 || s.notifHist || s.notifOpen > 0.01f;  // expanded view: bright when unread, dim for older items
    const bool idleBell = s.unread > 0;                 // idle pill: only while something is unread

    // ---- idle label
    const float idleA = Clamp01(1.f - s.progress * 2.5f);
    if (idleA > 0.01f) {
        const bool hasTimer = s.timerText && !s.timerText->empty();
        const float pad = idleBell ? 16.f : 0.f;  // room for the bell on the right
        const float labelRight = hasTimer ? w - 82.f - pad : w;
        const float labelLeft = hasTimer ? 0.f : 0.f;
        const float toastA = Clamp01(s.toastA);
        const float cardOwn = Clamp01(s.bannerP * 2.2f) * (s.logo ? 1.f : 0.f);  // the notification card owns the pill: clock and badges step aside
        const float quiet = (s.mini || s.hideIdle || s.musicIdle || s.mediaOn || s.tmAlert >= 0.f) ? 0.f : (1.f - toastA) * (1.f - cardOwn);  // the label and files badge give way to a toast
        // The idle pill holds one thing at a time: while it opens or closes only the clock is there. The files badge,
        // timer mark and mic dot appear only once the pill has settled, and they give way to toasts and the alert.
        const float qs = quiet * Clamp01(1.f - s.progress * 12.f) * (1.f - Clamp01(s.logoA * 3.f));  // ...and while a notification banner owns the pill
        if (s.clockText && !s.clockText->empty())
            DrawClock(labelLeft, labelRight, 0.f, h, *s.clockText, s.clockPrev ? *s.clockPrev : std::wstring(), s.clockRoll, idleA * quiet,
                      fLabel_.Get(), clockDigitW_, clockColonW_, 9.f);
        else
            Text(L"mydock", 6, fLabel_.Get(), D2D1::RectF(labelLeft, 0, labelRight, h), White(0.92f * idleA * quiet));
        const float L = s.idleExt * 0.5f;  // growth on each side: the logo lives in the left part, the bell in the right
        if (s.shelfCount > 0) {  // staged files: a tray icon with its count as a badge on the icon's corner
            const float ta = idleA * qs;
            const float tcx = L + 17.f, cy = h * 0.5f;
            { const float soft[3] = {1.f, 1.f, 1.f}; AccentGlow(tcx, cy, 17.f, 14.f, soft, 0.13f * ta); }  // a soft light behind the tray
            const float pop = s.shelfPop < 0.55f ? std::sin(s.shelfPop / 0.55f * 3.14159f) * (1.f - s.shelfPop / 0.55f) * 3.f : 0.f;  // a small hop when a file lands
            DrawIcon(IconKind::Shelf, tcx, cy - pop, 16.f, White(0.38f * ta), 2.2f);  // the filled body: the same drawing, fatter and fainter
            DrawIcon(IconKind::Shelf, tcx, cy - pop, 16.f, White(0.96f * ta));
            wchar_t cnt[8];
            if (s.shelfCount > 99) wcscpy_s(cnt, L"99+");
            else swprintf_s(cnt, L"%d", s.shelfCount);
            const UINT32 len = (UINT32)wcslen(cnt);
            Ptr<IDWriteTextLayout> lay;
            float tw = 6.f * (float)len, baseline = 0.f;
            const float em = fSmall_->GetFontSize();
            if (dw_ && SUCCEEDED(dw_->CreateTextLayout(cnt, len, fSmall_.Get(), 100.f, 30.f, &lay))) {
                lay->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                lay->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                lay->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(lay->GetMetrics(&tm))) tw = tm.widthIncludingTrailingWhitespace;
                DWRITE_LINE_METRICS lm{};
                UINT32 lc = 1;
                if (SUCCEEDED(lay->GetLineMetrics(&lm, 1, &lc))) baseline = lm.baseline;
            }
            const float k = 0.78f;  // the digits are drawn a little smaller than the shelf text
            const float bw = std::max(14.f, tw * k + 8.f), bh = 14.f;
            const float bx = tcx + 3.f, by = cy - 12.f;  // sits on the icon's top-right corner
            brush_->SetColor(D2D1::ColorF(0.f, 0.f, 0.f, ta));  // a dark ring cuts the badge cleanly into the icon
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx - 1.5f, by - 1.5f, bx + bw + 1.5f, by + bh + 1.5f), 8.5f, 8.5f), brush_.Get());
            brush_->SetColor(D2D1::ColorF(0.30f, 0.30f, 0.33f, ta));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx, by, bx + bw, by + bh), 7.f, 7.f), brush_.Get());
            if (lay) {  // digits have no descenders: centre their glyph height (about 0.7 em), not the line box
                D2D1_MATRIX_3X2_F tf;
                dc_->GetTransform(&tf);
                const float ccx = bx + bw * 0.5f, ccy = by + bh * 0.5f;
                dc_->SetTransform(D2D1::Matrix3x2F::Scale(k, k, D2D1::Point2F(ccx, ccy)) * tf);
                brush_->SetColor(White(0.97f * ta));
                dc_->DrawTextLayout(D2D1::Point2F(ccx - tw * 0.5f, ccy + 0.35f * em - baseline), lay.Get(), brush_.Get());
                dc_->SetTransform(tf);
            }
        }
        if (hasTimer) {
            DrawIcon(s.tmMode == 1 ? IconKind::Stopwatch : IconKind::Hourglass, w - 70.f - pad, h * 0.5f, s.tmMode == 1 ? 15.f : 12.f, White(0.7f * idleA * qs));
            Text(s.timerText->c_str(), (UINT32)s.timerText->size(), fBtn_.Get(),
                 D2D1::RectF(w - 60.f - pad, 0, w - 18.f - pad, h), White(0.85f * idleA * qs));
        }
        if (s.tmAlert >= 0.f && !s.mini && !s.hideIdle) {  // time's up: a shaking hourglass and the seconds since
            const float aa = idleA * (1.f - toastA);
            const float Lx = s.idleExt * 0.5f, t = s.musicT;
            const float burst = std::fmod(t, 1.6f) < 0.6f ? 1.f : 0.f;
            const float ang = std::sin(t * 55.f) * 11.f * burst;
            const D2D1_POINT_2F ic = D2D1::Point2F(Lx + 24.f, h * 0.5f);
            D2D1_MATRIX_3X2_F tf;
            dc_->GetTransform(&tf);
            dc_->SetTransform(D2D1::Matrix3x2F::Rotation(ang, ic) * tf);
            DrawIcon(IconKind::Hourglass, ic.x, ic.y, 18.f, D2D1::ColorF(1.f, 0.62f, 0.2f, aa));
            dc_->SetTransform(tf);
            const int sec = (int)s.tmAlert;
            wchar_t ov[24];
            if (sec < 60) swprintf_s(ov, L"+%ds", sec); else swprintf_s(ov, L"+%d:%02d", sec / 60, sec % 60);
            const float ax0 = Lx + 44.f, ax1 = w - Lx - (idleBell ? 34.f : 14.f);
            Text(L"Time's up", 9, fIdleT_.Get(), D2D1::RectF(ax0, 3.f, ax1, 18.f), White(0.95f * aa));
            Text(ov, (UINT32)wcslen(ov), fIdleA_.Get(), D2D1::RectF(ax0, 17.f, ax1, 31.f), D2D1::ColorF(1.f, 0.62f, 0.2f, 0.9f * aa));
        }
        if (s.mic != MicState::None && !(s.musicIdle && s.media && !s.mini && !s.hideIdle)) {
            brush_->SetColor(s.mic == MicState::Active ? D2D1::ColorF(0.204f, 0.78f, 0.349f, idleA * qs)
                                                       : D2D1::ColorF(1.f, 0.27f, 0.227f, idleA * qs));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w - 14.f - pad, h * 0.5f), 3.5f, 3.5f), brush_.Get());
        }
        if (toastA > 0.01f && s.toastText && !s.toastText->empty() && s.toastKind == 1) {
            // "Copied": a soft badge whose tick draws itself, one ring of light blooming out, then the words and a peek of what was copied
            const float age = s.toastAge, ta = toastA * idleA;
            const float cx = 24.f, cy = h * 0.5f;
            const bool tint = s.accA > 0.01f && s.musicIdle;
            const D2D1_COLOR_F base = tint ? D2D1::ColorF(s.acc[0], s.acc[1], s.acc[2], 1.f) : D2D1::ColorF(1.f, 1.f, 1.f, 1.f);
            const float pop = Clamp01(age / 0.22f), popE = 1.f - (1.f - pop) * (1.f - pop);
            const float over = 1.f + 0.14f * std::sin(pop * 3.14159265f);                     // a tiny overshoot as it lands
            brush_->SetColor(D2D1::ColorF(base.r, base.g, base.b, 0.22f * ta));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.5f * popE * over, 9.5f * popE * over), brush_.Get());
            const float bl = Clamp01((age - 0.14f) / 0.55f);
            if (bl > 0.f && bl < 1.f) {  // the bloom
                brush_->SetColor(D2D1::ColorF(base.r, base.g, base.b, 0.5f * (1.f - bl) * (1.f - bl) * ta));
                dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.5f + 12.f * bl, 9.5f + 12.f * bl), brush_.Get(), 1.2f);
            }
            const float ct = Clamp01((age - 0.10f) / 0.30f);  // the tick draws itself in two strokes
            const D2D1_POINT_2F a0 = D2D1::Point2F(cx - 4.2f, cy + 0.4f), a1 = D2D1::Point2F(cx - 1.3f, cy + 3.3f), a2 = D2D1::Point2F(cx + 4.4f, cy - 3.2f);
            brush_->SetColor(White(0.97f * ta));
            const float c1 = Clamp01(ct * 2.f), c2 = Clamp01(ct * 2.f - 1.f);
            if (c1 > 0.f) dc_->DrawLine(a0, D2D1::Point2F(a0.x + (a1.x - a0.x) * c1, a0.y + (a1.y - a0.y) * c1), brush_.Get(), 1.9f);
            if (c2 > 0.f) dc_->DrawLine(a1, D2D1::Point2F(a1.x + (a2.x - a1.x) * c2, a1.y + (a2.y - a1.y) * c2), brush_.Get(), 1.9f);
            const float te = Clamp01((age - 0.16f) / 0.28f), tE = 1.f - (1.f - te) * (1.f - te) * (1.f - te);
            const float right = w - (idleBell ? 32.f : 12.f);
            const bool two = s.toastSub && !s.toastSub->empty();  // "Copied" over a grey peek of what was copied, left-aligned like the music title
            Text(s.toastText->c_str(), (UINT32)s.toastText->size(), fIdleT_.Get(), D2D1::RectF(42.f + (1.f - tE) * 8.f, two ? 3.f : 0.f, right, two ? 18.f : h), White(0.95f * tE * ta));
            if (two) {
                const float se = Clamp01((age - 0.30f) / 0.30f);
                Text(s.toastSub->c_str(), (UINT32)s.toastSub->size(), fIdleA_.Get(), D2D1::RectF(42.f + (1.f - se) * 6.f, 17.f, right, 31.f), White(0.5f * se * ta));
            }
        } else if (toastA > 0.01f && s.toastText && !s.toastText->empty()) {
            const D2D1_COLOR_F ic = s.toastWarn ? D2D1::ColorF(1.f, 0.54f, 0.17f, toastA * idleA) : White(0.92f * toastA * idleA);
            DrawIcon((IconKind)s.toastIcon, 24.f, h * 0.5f, 15.f, ic);
            Text(s.toastText->c_str(), (UINT32)s.toastText->size(), fLabel_.Get(),
                 D2D1::RectF(36.f, 0.f, w - (idleBell ? 32.f : 12.f), h), White(0.92f * toastA * idleA));
        }
        if (s.musicIdle && s.media && !s.mini && !s.hideIdle && s.tmAlert < 0.f) {  // collapsed while music plays: art left, title, level bars right
            // a record turning on the left, title over artist, live level bars on the right. While a notification
            // preview widens the pill, this stays centred and the logo / bell take the growth zones either side.
            const float ma = idleA * (1.f - toastA) * (1.f - cardOwn), Lx = s.idleExt * 0.5f;  // (the now-playing pill gives way to the notification card)
            const bool bellInline = idleBell && Lx < 20.f;  // bell shares the right end with the bars
            const float rb = bellInline ? 20.f : 0.f;
            const float tx0 = Lx + 39.f, tx1 = w - Lx - 36.f - rb - (s.tmActive ? 18.f : 0.f);
            const bool lyr = s.lyricsOn && s.idleLyric && !s.idleLyric->empty();
            if (s.accA > 0.01f) {  // the album colour: a halo under the record and a glow under the words that breathes with the music
                const float pg = 0.45f + 0.55f * s.playA;  // paused: the glow settles
                AccentGlow(Lx + 20.f, h * 0.5f, 30.f + 8.f * Clamp01(s.trackPulse), 24.f, s.acc, (0.26f + 0.34f * Clamp01(s.trackPulse)) * s.accA * ma * pg);
                AccentGlow((tx0 + tx1) * 0.5f, h * 0.5f, (tx1 - tx0) * 0.62f, 24.f, s.acc,
                           ((lyr ? 0.14f + 0.28f * Clamp01(s.level * 1.3f) + 0.22f * Clamp01(s.lyricPulse) : 0.06f) + 0.3f * Clamp01(s.trackPulse)) * s.accA * ma * pg);
            }
            DrawVinyl(*s.media, Lx + 20.f, h * 0.5f, 12.5f, s.vinylDeg, ma, s.vinylSwap);  // on a track change the label swaps mid-spin
            if (lyr) {  // lyrics mode: the current line rolls in, long lines split in two halves
                const float e = 1.f - (1.f - Clamp01(s.idleLyricRoll)) * (1.f - Clamp01(s.idleLyricRoll)) * (1.f - Clamp01(s.idleLyricRoll));
                dc_->PushAxisAlignedClip(D2D1::RectF(tx0 - 2.f, 0.f, tx1 + 2.f, h), D2D1_ANTIALIAS_MODE_ALIASED);
                if (s.idleLyricRoll < 1.f && s.idleLyricPrev && !s.idleLyricPrev->empty())
                    IdleLyricLine(*s.idleLyricPrev, tx0, tx1, h, -e * 9.f, ma * (1.f - e));
                IdleLyricLine(*s.idleLyric, tx0, tx1, h, (1.f - e) * 9.f, ma * e);
                dc_->PopAxisAlignedClip();
            } else {  // title / artist; when the track changes the old words roll up and out while the new roll in
                const float tr = Clamp01(s.trackRoll), te = 1.f - (1.f - tr) * (1.f - tr) * (1.f - tr);
                const bool rolling = tr < 1.f && s.prevTitle && !s.prevTitle->empty();
                const bool two = !s.media->artist.empty();
                const float ty0 = two ? 3.f : 0.f, ty1 = two ? 18.f : h, ay0 = 17.f, ay1 = 31.f;
                dc_->PushAxisAlignedClip(D2D1::RectF(tx0 - 2.f, 0.f, tx1 + 2.f, h), D2D1_ANTIALIAS_MODE_ALIASED);
                if (rolling) {
                    const float o = -te * 9.f, pa = ma * (1.f - te);
                    Text(s.prevTitle->c_str(), (UINT32)s.prevTitle->size(), fIdleT_.Get(), D2D1::RectF(tx0, ty0 + o, tx1, ty1 + o), White(0.95f * pa));
                    if (two && s.prevArtist && !s.prevArtist->empty())
                        Text(s.prevArtist->c_str(), (UINT32)s.prevArtist->size(), fIdleA_.Get(), D2D1::RectF(tx0, ay0 + o, tx1, ay1 + o), White(0.48f * pa));
                }
                const float o2 = rolling ? (1.f - te) * 9.f : 0.f, na = rolling ? ma * te : ma;
                Text(s.media->title.c_str(), (UINT32)s.media->title.size(), fIdleT_.Get(), D2D1::RectF(tx0, ty0 + o2, tx1, ty1 + o2), White(0.95f * na));
                if (two) Text(s.media->artist.c_str(), (UINT32)s.media->artist.size(), fIdleA_.Get(), D2D1::RectF(tx0, ay0 + o2, tx1, ay1 + o2), White(0.48f * na));
                dc_->PopAxisAlignedClip();
            }
            if (s.playA < 0.99f) {  // paused: a tiny pause glyph over the record's centre
                const float ga = (1.f - s.playA) * ma;
                const float gx = Lx + 20.f, gy = h * 0.5f;
                brush_->SetColor(D2D1::ColorF(0.04f, 0.04f, 0.045f, 0.62f * ga));
                dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), 5.6f, 5.6f), brush_.Get());
                brush_->SetColor(White(0.92f * ga));
                dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(gx - 2.6f, gy - 3.f, gx - 0.9f, gy + 3.f), 0.8f, 0.8f), brush_.Get());
                dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(gx + 0.9f, gy - 3.f, gx + 2.6f, gy + 3.f), 0.8f, 0.8f), brush_.Get());
            }
            if (s.mic != MicState::None) {  // the mic dot rides the record's upper-right edge (clickable: mute / unmute)
                const D2D1_POINT_2F mp = D2D1::Point2F(Lx + 31.f, h * 0.5f - 8.5f);
                brush_->SetColor(D2D1::ColorF(0.f, 0.f, 0.f, 0.85f * ma));
                dc_->FillEllipse(D2D1::Ellipse(mp, 5.2f, 5.2f), brush_.Get());
                brush_->SetColor(s.mic == MicState::Active ? D2D1::ColorF(0.204f, 0.78f, 0.349f, ma) : D2D1::ColorF(1.f, 0.27f, 0.227f, ma));
                dc_->FillEllipse(D2D1::Ellipse(mp, 3.4f, 3.4f), brush_.Get());
            }
            const int nb = 4;
            const float bx0 = w - Lx - 12.f - rb - (nb * 2.6f + (nb - 1) * 2.4f);
            {   // the bars wear the album colour (white when there is none) and dim while paused
                const float mixk = 0.7f * s.accA, ba = (0.35f + 0.55f * s.playA) * ma;
                brush_->SetColor(D2D1::ColorF(1.f + (s.acc[0] - 1.f) * mixk, 1.f + (s.acc[1] - 1.f) * mixk, 1.f + (s.acc[2] - 1.f) * mixk, ba));
            }
            for (int b = 0; b < nb; ++b) {
                float f = 0.4f * (0.3f + 0.7f * s.playA);  // no meter to read: a calm static shape
                if (s.levelOk) {
                    const float wob = 0.55f + 0.45f * std::sin(s.musicT * (6.5f + 1.9f * b) + 1.7f * b);
                    f = 0.12f + 0.88f * Clamp01(s.level * 1.25f) * wob;
                }
                const float bh = 3.f + 15.f * f, bx = bx0 + b * 5.f;
                dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx, h * 0.5f - bh * 0.5f, bx + 2.6f, h * 0.5f + bh * 0.5f), 1.3f, 1.3f), brush_.Get());
            }
            if (s.tmActive) {  // a small timer / stopwatch mark next to the bars
                const float ix = bx0 - 12.f;
                DrawIcon(s.tmMode == 1 ? IconKind::Stopwatch : IconKind::Hourglass, ix, h * 0.5f, s.tmMode == 1 ? 14.f : 11.f, White(0.78f * ma));
            }
        }
        if (idleBell && s.mini) {  // fullscreen: nothing but the bell, swinging
            // filled bell: the outline redrawn with a fat stroke closes the inside
            DrawIcon(IconKind::Bell, w * 0.5f, h * 0.5f, 12.f, White(0.95f * idleA), 4.2f, s.bellRot, 12.f, 3.f);
            DrawIcon(IconKind::Bell, w * 0.5f, h * 0.5f, 12.f, White(0.95f * idleA), 1.f, s.bellRot, 12.f, 3.f);
        } else if (idleBell) {
            DrawIcon(IconKind::Bell, w - 17.f, h * 0.5f, 12.f, White(0.9f * idleA * (1.f - toastA) * (1.f - (s.logo ? Clamp01(s.bannerP * 2.2f) : 0.f))), 1.f, s.bellRot, 12.f, 3.f);  // (not `quiet`: the music pill hides that, the bell must stay)
            if (s.dnd) ball(w - 11.f, h * 0.5f - 6.f, idleA);
        }
    }

    // ---- expanded content
    const float expAll = Clamp01((s.progress - 0.45f) / 0.55f) * Clamp01(s.contentGate);
    const float expA = expAll * (1.f - s.notifOpen);  // slides fade out while the list is open
    if (expAll > 0.01f) {
        if (showBell) {  // bell, top right of every expanded slide
            const bool unread = s.unread > 0;
            DrawIcon(IconKind::Bell, w - 22.f, 20.f, 14.f, White((unread || s.notifOpen > 0.5f ? 0.92f : 0.45f) * expAll), 1.f, s.bellRot, 12.f, 3.f);
            if (unread && s.dnd) ball(w - 16.f, 13.f, expAll);
            if (s.unread > 1) {
                wchar_t n[8];
                swprintf_s(n, L"%d", s.unread > 99 ? 99 : s.unread);
                Text(n, (UINT32)wcslen(n), fSmall_.Get(), D2D1::RectF(w - 48.f, 11.f, w - 33.f, 29.f), White(0.65f * expAll));
            }
        }
        {
            const auto* titles = s.slideTitles;
            const auto* ids = s.slideIds;
            const int count = titles ? (int)titles->size() : 0;
            if (count == 0) {
                Text(L"No slides enabled", 17, fSmall_.Get(), D2D1::RectF(0, 0, w, h), White(0.6f * expA));
            } else {
                for (int i = 0; i < count; ++i) {
                    const float d = (float)i - s.slidePos;
                    if (std::fabs(d) >= 1.f) continue;
                    const float a = (1.f - std::fabs(d)) * expA;
                    const float shift = d * w * 0.55f;
                    if (ids && i < (int)ids->size() && (*ids)[i] == L"clipboard") {
                        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0 + shift, 0));
                        DrawDock(w, h, a * (1.f - s.dock.clipOpen), s.dock);
                        if (s.dock.clipOpen > 0.01f) {  // the clipboard panel fades in over the shelf, like the notification list
                            DockScene pd = s.dock;
                            pd.view = 0.f;
                            pd.panel = true;
                            DrawDock(w, h, a * s.dock.clipOpen, pd);
                        }
                        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0));
                        continue;
                    }
                    const float cx = w * 0.5f + shift;
                    if (s.media && !s.homeIdle && ids && i < (int)ids->size() && (*ids)[i] == L"music") {
                        DrawMusicSlide(s, cx - w * 0.5f, w, a);
                        continue;
                    }
                    if (ids && i < (int)ids->size() && (*ids)[i] == L"controls") {
                        DrawControlsSlide(s, cx - w * 0.5f, w, a);
                        continue;
                    }
                    if (ids && i < (int)ids->size() && (*ids)[i] == L"clock" && s.tmText) {
                        DrawTimerSlide(s, cx - w * 0.5f, w, a);
                        continue;
                    }
                    if (s.homeIdle && ids && i < (int)ids->size() && (*ids)[i] == L"music") {  // nothing playing: time, day and date
                        if (s.clockText && !s.clockText->empty())
                            DrawClock(cx - w * 0.5f, cx + w * 0.5f, 22.f, 68.f, *s.clockText, s.clockPrev ? *s.clockPrev : std::wstring(),
                                      s.clockRoll, a, fClock_.Get(), bigDigitW_, bigColonW_, 14.f);
                        if (s.dateText && !s.dateText->empty())
                            Text(s.dateText->c_str(), (UINT32)s.dateText->size(), fSmall_.Get(),
                                 D2D1::RectF(cx - w * 0.5f, 66.f, cx + w * 0.5f, 84.f), White(0.55f * a));
                        if (s.batPct >= 0 && (s.batAc || s.batPct <= 30)) {  // only when it matters: charging, or running low
                            const float bx = cx - w * 0.5f + 36.f, by = 20.f;
                            DrawIcon(s.batAc ? IconKind::BatteryBolt : IconKind::Battery, bx + 7.f, by, 15.f, White((s.batPct <= 15 && !s.batAc ? 0.95f : 0.7f) * a));
                            wchar_t bt[8];
                            swprintf_s(bt, L"%d%%", s.batPct);
                            Text(bt, (UINT32)wcslen(bt), fSmall_.Get(), D2D1::RectF(bx + 17.f, by - 9.f, bx + 49.f, by + 9.f), White(0.7f * a));
                        }
                        continue;
                    }
                    const std::wstring& t = (*titles)[i];
                    Text(t.c_str(), (UINT32)t.size(), fTitle_.Get(),
                         D2D1::RectF(cx - w * 0.5f, h * 0.30f, cx + w * 0.5f, h * 0.30f + 30.f), White(0.95f * a));
                    wchar_t sub[32];
                    swprintf_s(sub, L"%d of %d", i + 1, count);
                    Text(sub, (UINT32)wcslen(sub), fSmall_.Get(),
                         D2D1::RectF(cx - w * 0.5f, h * 0.30f + 30.f, cx + w * 0.5f, h * 0.30f + 50.f), White(0.45f * a));
                }
                if (count > 1) {  // navigation icons (one per slide): dull grey when idle, lit white + soft glow when active
                    const NavMetrics nm = NavFor(w);
                    const float gap = nm.gap, cy = h - nm.fromBottom;
                    const float iconSize = nm.size;  // same size for every icon, active or not
                    const float startX = w * 0.5f - gap * (count - 1) * 0.5f;
                    for (int i = 0; i < count; ++i) {
                        const float k = 1.f - std::min(1.f, std::fabs((float)i - s.slidePos));  // 1 = active, eases while sliding
                        const float cx = startX + i * gap;
                        const float shelfPopY = (id0IsShelf(ids, i) && s.shelfPop < 0.55f) ? std::sin(s.shelfPop / 0.55f * 3.14159f) * (1.f - s.shelfPop / 0.55f) * 3.5f : 0.f;
                        const float lift = 1.5f * k + shelfPopY;  // the active icon floats up a little (the shelf icon also hops when a file lands)
                        const std::wstring empty;
                        const std::wstring& id = (ids && i < (int)ids->size()) ? (*ids)[i] : empty;
                        const bool hasFiles = id == L"clipboard" && s.shelfCount > 0;
                        const bool tmLive = id == L"clock" && (s.tmActive || s.tmAlert >= 0.f);  // a live timer: a ring around the icon
                        const float grey = hasFiles ? std::max(0.88f, 0.40f + 0.60f * k) : 0.40f + 0.60f * k;  // 0.40 = dull, 1.0 = white
                        const D2D1_COLOR_F col = D2D1::ColorF(grey, grey, grey, (0.55f + 0.45f * k) * expA);
                        IconKind kind;
                        if (IconForSlide(id, kind)) {
                            if (k > 0.02f) {  // glow from behind: the same icon redrawn with fatter, fainter strokes
                                DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.05f * k * expA), 6.0f);
                                DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.08f * k * expA), 4.0f);
                                DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.12f * k * expA), 2.7f);
                            }
                            if (hasFiles) DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.40f * expA), 2.3f);  // the fill: kept thin so the tray's shape still reads
                            DrawIcon(kind, cx, cy - lift, iconSize, col);
                            if (tmLive) {  // a thin ring around the icon: time left (timer) or the minute sweeping round (stopwatch)
                                const float rr2 = iconSize * 0.80f, cyy = cy - lift;
                                const bool up = s.tmAlert >= 0.f;
                                const float pulse = 0.5f + 0.5f * std::sin(s.musicT * 9.f);
                                const float frac = up ? 1.f : Clamp01(s.tmFrac);
                                const bool low = !up && s.tmMode == 0 && s.tmFrac < 0.1f;
                                const D2D1_COLOR_F rc = (up || low) ? White((up ? 0.55f + 0.45f * pulse : 0.6f + 0.4f * pulse) * expA)  // white only: it pulses when time is nearly up
                                                                    : White(0.92f * expA);
                                brush_->SetColor(White(0.12f * expA));
                                dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cyy), rr2, rr2), brush_.Get(), 1.f);  // the track
                                brush_->SetColor(rc);
                                if (frac >= 0.995f) {
                                    dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cyy), rr2, rr2), brush_.Get(), 1.2f);
                                } else if (frac > 0.004f && d2dFactory_) {
                                    Ptr<ID2D1PathGeometry> pg;
                                    Ptr<ID2D1GeometrySink> sink;
                                    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&pg)) && SUCCEEDED(pg->Open(&sink))) {
                                        const float ang = frac * 6.2831853f;
                                        const D2D1_POINT_2F p0 = D2D1::Point2F(cx, cyy - rr2), p1 = D2D1::Point2F(cx + rr2 * std::sin(ang), cyy - rr2 * std::cos(ang));
                                        sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
                                        sink->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(rr2, rr2), 0.f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                                                      frac > 0.5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                                        sink->Close();
                                        dc_->DrawGeometry(pg.Get(), brush_.Get(), 1.2f, iconStroke_.Get());
                                    }
                                }
                            }
                        } else {  // unknown slide id: fall back to the old dot
                            brush_->SetColor(col);
                            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.5f + k, 2.5f + k), brush_.Get());
                        }
                    }
                }
            }
        }
    }
    // ---- notification centre (slides in over the slides, closing it marks everything read)
    if (s.notifOpen > 0.01f && expAll > 0.01f) DrawNotifList(s, x0, w, h, expAll);
    if (expAll > 0.01f && s.launchA < 0.99f) {  // the launcher's door: top-left of every expanded slide
        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0.f));
        DrawIcon(IconKind::Magnifier, 16.f, 16.f, 13.f, White(0.5f * expAll * (1.f - s.notifOpen) * (1.f - s.dock.clipOpen) * (1.f - s.launchA)));
    }
    if (pillClip) dc_->PopAxisAlignedClip();
    if (s.launchA > 0.004f) DrawLauncher(s, x0, w, h);
    if (s.logo && s.logoA > 0.01f) {  // the newest unread app's logo: idle preview -> glides to a chip beside the bell -> shrinks into the bell
        // The card's own height also raises `progress`; that must not count as the pill opening, or the text never appears.
        const float pr = s.bannerP > 0.001f ? 0.f : s.progress;
        const float e = pr * pr * (3.f - 2.f * pr);
        const float Lx = s.idleExt * 0.5f;
        float lx = std::max(Lx * 0.5f, 14.f) + ((w - 62.f) - std::max(Lx * 0.5f, 14.f)) * e;
        float ly = kIdleH * 0.5f + (20.f - kIdleH * 0.5f) * e;
        lx += ((w - 22.f) - lx) * s.logoShrink;
        ly += (20.f - ly) * s.logoShrink;
        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0.f));
        const float bp = s.bannerP * (1.f - e);  // the preview card (idle pill only)
        if (bp > 0.001f) {
            lx += (26.f - lx) * bp;
            ly += (h * 0.5f - ly) * bp;
        }
        // the card's extra room goes to the words: the logo stays small, no plate
        DrawAppIcon(*s.logo, lx, ly, (17.f + 5.f * bp) * (1.f - 0.4f * s.logoShrink), s.logoA);
        if (bp > 0.05f) {  // the bell rides on the card's top right (count beside it when there are several)
            const float ba = bp * s.logoA * (1.f - s.logoShrink);
            DrawIcon(IconKind::Bell, w - 20.f, 21.f, 12.f, White(0.92f * ba), 1.f, s.bellRot, 12.f, 3.f);
            if (s.unread > 1) {
                wchar_t n[8];
                swprintf_s(n, L"%d", s.unread > 99 ? 99 : s.unread);
                Text(n, (UINT32)wcslen(n), fSmall_.Get(), D2D1::RectF(w - 46.f, 12.f, w - 33.f, 30.f), White(0.6f * ba));
            }
        }
        const float ta = Clamp01((bp - 0.55f) / 0.45f) * s.logoA * (1.f - s.logoShrink);  // text follows once the card has mostly grown
        if (ta > 0.01f) DrawBannerText(*s.logo, s.bannerMode, w, h, ta);
    }
    if (s.debugText && !s.debugText->empty() && s.progress > 0.5f) {
        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0.f));
        Text(s.debugText->c_str(), (UINT32)s.debugText->size(), fSmall_.Get(), D2D1::RectF(6.f, 0.f, w - 6.f, 12.f), White(0.5f));
    }
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());

    // Drop ripples: soft rings from the drop point, clipped to the pill. Quick and faint on purpose.
    if (!s.dock.ripples.empty()) {
        constexpr float kRippleSec = 0.25f, kRippleStrength = 0.1f;
        Ptr<ID2D1RoundedRectangleGeometry> clip;
        if (d2dFactory_ && SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(rr, &clip))) {
            dc_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
            for (const RippleDraw& rp : s.dock.ripples) {
                const float u = Clamp01(rp.age / kRippleSec);
                for (int i = 0; i < 2; ++i) {
                    const float uu = u - 0.12f * (float)i;
                    if (uu <= 0.f || uu >= 1.f) continue;
                    const float e = 1.f - std::pow(1.f - uu, 3.f);
                    brush_->SetColor(White((1.f - uu) * kRippleStrength * (i ? 0.5f : 0.9f)));
                    dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x0 + rp.x, rp.y), e * 230.f, e * 230.f), brush_.Get(),
                                     2.2f * (1.f - uu) + 0.5f);
                }
            }
            dc_->PopLayer();
        }
    }
    if (contentLayer) dc_->PopLayer();
}



// ------------------------------------------------------------------ launcher
float Renderer::TextW(IDWriteTextFormat* f, const wchar_t* t, UINT32 n) {
    if (!dw_ || !f || n == 0) return 0.f;
    Ptr<IDWriteTextLayout> lay;
    if (FAILED(dw_->CreateTextLayout(t, n, f, 2000.f, 40.f, &lay))) return 0.f;
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

// The notification card's text: the sender, then up to two lines of the message cut with "..." (like macOS).
// The notification centre: the same app's notifications stack into one card (tap to open the stack), every row shows
// how long ago it came, and the row under the cursor offers dismiss and quiet.
void Renderer::DrawNotifList(const Scene& s, float x0, float w, float h, float expAll) {
    const float a = expAll * s.notifOpen;
    const float lift = (1.f - s.notifOpen) * 8.f;  // drifts up into place
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, lift));
    Text(L"Notifications", 13, fHdr_.Get(), D2D1::RectF(20.f, 10.f, w - 120.f, 30.f), White(0.92f * a));
    {  // Silent (Do Not Disturb): the bell, struck through when it is on
        const bool on = s.dnd;
        const float bx = w - 84.f, by = 20.f;
        if (on) {
            brush_->SetColor(White(0.9f * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx - 14.f, by - 11.f, bx + 14.f, by + 11.f), 11.f, 11.f), brush_.Get());
        }
        const D2D1_COLOR_F ic = on ? D2D1::ColorF(0.06f, 0.06f, 0.07f, a) : White(0.55f * a);
        DrawIcon(IconKind::Bell, bx, by, 13.f, ic);
        brush_->SetColor(ic);
        dc_->DrawLine(D2D1::Point2F(bx - 6.f, by - 6.f), D2D1::Point2F(bx + 6.f, by + 6.f), brush_.Get(), 1.4f);
    }
    const size_t nn = s.notifs ? s.notifs->size() : 0;
    const size_t nr = s.nrows ? s.nrows->size() : 0;
    if (nn) DrawIcon(IconKind::Clear, w - 52.f, 20.f, 13.f, White(0.55f * a));
    const float top = kNotifTop, rowH = kNotifRowH, bottom = h - 8.f;
    if (!nr) {
        Text(L"No notifications", 16, fSmall_.Get(), D2D1::RectF(0, top, w, bottom), White(0.45f * a));
        return;
    }
    dc_->PushAxisAlignedClip(D2D1::RectF(8.f, top - 2.f, w - 8.f, bottom), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    auto ago = [&](long long t) -> std::wstring {
        const long long d = std::max(0ll, s.nowTime - t);
        if (!t || d < 45) return L"now";
        if (d < 3600) return std::to_wstring(d / 60 + (d % 60 >= 30 ? 1 : 0)) + L"m";
        if (d < 86400) return std::to_wstring(d / 3600) + L"h";
        return std::to_wstring(d / 86400) + L"d";
    };
    for (size_t i = 0; i < nr; ++i) {
        const NRow& row = (*s.nrows)[i];
        const NotifLine& nl = (*s.notifs)[row.ni];
        const float y = top + ((float)i - s.notifScroll) * rowH;
        if (y > bottom || y + rowH < top - 4.f) continue;
        const float edge = std::min(Clamp01((y - top + 14.f) / 22.f), Clamp01((bottom - y - 2.f) / 18.f));  // rows fade at the list's edges
        const float ra = a * (0.35f + 0.65f * edge);
        const bool hov = s.notifHover == (int)i;
        const float ind = row.kind == 2 ? 14.f : 0.f;
        const float cl = 10.f + ind, cr = w - 10.f, ct = y + 2.f, cb = y + rowH - 8.f;
        if (row.kind == 1 && !row.open) {  // the edges of the cards stacked behind the first one
            brush_->SetColor(White(0.028f * ra));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cl + 8.f, cb - 4.f, cr - 8.f, cb + 3.f), 8.f, 8.f), brush_.Get());
            brush_->SetColor(White(0.018f * ra));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cl + 16.f, cb - 4.f, cr - 16.f, cb + 6.f), 8.f, 8.f), brush_.Get());
        }
        brush_->SetColor(White((nl.read ? 0.05f : 0.085f) * ra + (hov ? 0.045f * ra : 0.f)));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cl, ct, cr, cb), 12.f, 12.f), brush_.Get());
        const float icx = cl + 20.f, icy = (ct + cb) * 0.5f;
        if (nl.iconKey) DrawAppIcon(nl, icx, icy, 24.f, (nl.read ? 0.6f : 1.f) * ra);
        else {
            brush_->SetColor(White(0.18f * ra));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icx, icy), 11.f, 11.f), brush_.Get());
        }
        if (!nl.read) {  // unread: a white dot on the icon's corner
            brush_->SetColor(White(0.95f * ra));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icx - 10.f, icy - 11.f), 3.4f, 3.4f), brush_.Get());
        }
        const float tx = cl + 40.f;
        const std::wstring when = ago(nl.when);
        const float btnW = hov ? 62.f : 0.f;  // room for the two buttons while hovered
        const float whenW = TextW(fIdleA_.Get(), when.c_str(), (UINT32)when.size());
        const std::wstring& sender = nl.title.empty() ? nl.app : nl.title;
        Text(sender.c_str(), (UINT32)sender.size(), fHdr_.Get(), D2D1::RectF(tx, ct + 6.f, cr - 14.f - whenW - 8.f - btnW, ct + 22.f), White((nl.read ? 0.66f : 0.97f) * ra));
        if (!hov) Text(when.c_str(), (UINT32)when.size(), fIdleA_.Get(), D2D1::RectF(cr - 12.f - whenW, ct + 8.f, cr - 12.f, ct + 22.f), White(0.38f * ra));
        std::wstring sub = !nl.body.empty() ? nl.body : nl.app;
        for (auto& ch : sub) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        float subR = cr - 14.f;
        if (row.kind == 1) {  // the stack's size
            const std::wstring cnt = (row.open ? L"\u2212" : L"+") + std::to_wstring(row.open ? row.count : row.count - 1);
            const float cw = TextW(fIdleA_.Get(), cnt.c_str(), (UINT32)cnt.size()) + 10.f;
            brush_->SetColor(White(0.11f * ra));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cr - 12.f - cw, cb - 19.f, cr - 12.f, cb - 6.f), 6.5f, 6.5f), brush_.Get());
            Text(cnt.c_str(), (UINT32)cnt.size(), fIdleA_.Get(), D2D1::RectF(cr - 12.f - cw + 5.f, cb - 19.f, cr - 12.f - 2.f, cb - 6.f), White(0.78f * ra));
            subR = cr - 12.f - cw - 8.f;
        }
        Text(sub.c_str(), (UINT32)sub.size(), fSmall_.Get(), D2D1::RectF(tx, ct + 23.f, subR, ct + 40.f), White((nl.read ? 0.38f : 0.62f) * ra));
        if (hov) {  // quiet (bell with a slash) and dismiss (x)
            const float by = ct + 15.f, xq = cr - 52.f, xd = cr - 24.f;
            const bool hq = s.notifHoverPart == 2, hd = s.notifHoverPart == 1;
            brush_->SetColor(White((hq ? 0.18f : 0.08f) * ra));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(xq, by), 11.f, 11.f), brush_.Get());
            brush_->SetColor(White((hd ? 0.18f : 0.08f) * ra));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(xd, by), 11.f, 11.f), brush_.Get());
            DrawIcon(IconKind::Bell, xq, by, 11.f, White(0.9f * ra), 1.f, 0.f, 12.f, 3.f);
            brush_->SetColor(White(0.9f * ra));
            dc_->DrawLine(D2D1::Point2F(xq - 5.f, by + 5.f), D2D1::Point2F(xq + 5.f, by - 5.f), brush_.Get(), 1.4f);
            dc_->DrawLine(D2D1::Point2F(xd - 4.f, by - 4.f), D2D1::Point2F(xd + 4.f, by + 4.f), brush_.Get(), 1.5f);
            dc_->DrawLine(D2D1::Point2F(xd + 4.f, by - 4.f), D2D1::Point2F(xd - 4.f, by + 4.f), brush_.Get(), 1.5f);
        }
    }
    dc_->PopAxisAlignedClip();
}

void Renderer::DrawBannerText(const NotifLine& n, int mode, float w, float h, float alpha) {
    if (!dw_ || !fMedT_ || !fRow_) return;
    const float tx = 48.f, tw = std::max(40.f, w - tx - 44.f);  // room on the right for the bell and the count
    const std::wstring sender = n.title.empty() ? n.app : n.title;
    const float top = mode == 0 ? 9.f : 8.f;
    Text(sender.c_str(), (UINT32)sender.size(), fMedT_.Get(), D2D1::RectF(tx, top, tx + tw, top + 19.f), White(0.97f * alpha));
    std::wstring body = mode == 0 ? n.body : n.app;
    if (body.empty()) body = n.app;
    if (body.empty()) return;
    auto layoutFor = [&](const std::wstring& t) {
        Ptr<IDWriteTextLayout> lay;
        if (SUCCEEDED(dw_->CreateTextLayout(t.c_str(), (UINT32)t.size(), fRow_.Get(), tw, 200.f, &lay))) lay->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        return lay;
    };
    const UINT32 maxLines = mode == 0 ? 2u : 1u;
    for (int guard = 0; guard < 40; ++guard) {  // shorten until it fits in maxLines, ending in "..."
        Ptr<IDWriteTextLayout> lay = layoutFor(body);
        if (!lay) return;
        UINT32 cnt = 0;
        lay->GetLineMetrics(nullptr, 0, &cnt);
        if (cnt <= maxLines) break;
        std::vector<DWRITE_LINE_METRICS> lm(cnt);
        lay->GetLineMetrics(lm.data(), cnt, &cnt);
        size_t keep = 0;
        for (UINT32 i = 0; i < maxLines; ++i) keep += lm[i].length;
        if (guard > 0 && body.size() > 4) keep = body.size() - 4;
        keep = std::min(keep, body.size());
        while (keep > 1 && iswspace(body[keep - 1])) --keep;
        body = body.substr(0, keep > 3 ? keep - (guard == 0 ? 1 : 0) : keep);
        while (!body.empty() && (iswspace(body.back()) || body.back() == L'.')) body.pop_back();
        body += L"\u2026";
    }
    const float by = top + 21.f;
    Text(body.c_str(), (UINT32)body.size(), fRow_.Get(), D2D1::RectF(tx, by, tx + tw, std::min(h - 4.f, by + 36.f)), White((mode == 0 ? 0.66f : 0.45f) * alpha));
}

void Renderer::DrawLauncher(const Scene& s, float x0, float w, float h) {
    const float a = Clamp01(s.launchA);
    const float e = a * a * (3.f - 2.f * a);
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0.f));
    // Underglow, like a car's: a soft light that spills out from under the pill. The album's colour while music plays,
    // otherwise a calm white. (Drawn first: the pill's own cover below hides the part that falls inside it.)
    {
        const float m = s.mediaOn ? Clamp01(s.accA) : 0.f;
        const float c[3] = {1.f + (s.acc[0] - 1.f) * m, 1.f + (s.acc[1] - 1.f) * m, 1.f + (s.acc[2] - 1.f) * m};
        const float al = (0.30f + 0.22f * m) * e;
        const D2D1_GRADIENT_STOP st[4] = {{0.f, D2D1::ColorF(c[0], c[1], c[2], al)},
                                          {0.45f, D2D1::ColorF(c[0], c[1], c[2], al * 0.42f)},
                                          {0.75f, D2D1::ColorF(c[0], c[1], c[2], al * 0.12f)},
                                          {1.f, D2D1::ColorF(c[0], c[1], c[2], 0.f)}};
        Ptr<ID2D1GradientStopCollection> coll;
        Ptr<ID2D1RadialGradientBrush> rb;
        if (SUCCEEDED(dc_->CreateGradientStopCollection(st, 4, &coll))) {
            const float rx = w * 0.5f + 26.f, ry = 38.f, cy = h - 8.f;
            if (SUCCEEDED(dc_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(w * 0.5f, cy), D2D1::Point2F(0.f, 0.f), rx, ry), coll.Get(), &rb)))
                dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w * 0.5f, cy), rx, ry), rb.Get());
        }
    }
    if (pillGeo_) {  // the slide underneath dims away (the same matte black as the pill)
        brush_->SetColor(D2D1::ColorF(0.039f, 0.039f, 0.043f, std::min(1.f, 1.35f * e)));
        dc_->FillGeometry(pillGeo_.Get(), brush_.Get());
    }
    // The bar: grows out of the little magnifier in the corner.
    const float bx0 = kLnPadX, bx1full = w - kLnPadX, by0 = kLnBarY0, by1 = kLnBarY0 + kLnBarH;
    const float bx1 = bx0 + 32.f + (bx1full - bx0 - 32.f) * e;
    brush_->SetColor(White(0.075f * e));
    dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx0, by0, bx1, by1), 16.f, 16.f), brush_.Get());
    brush_->SetColor(White(0.12f * e));
    dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx0 + 0.5f, by0 + 0.5f, bx1 - 0.5f, by1 - 0.5f), 16.f, 16.f), brush_.Get(), 1.f);
    DrawIcon(IconKind::Magnifier, bx0 + 16.f, (by0 + by1) * 0.5f, 14.f, White(0.75f * a));
    const float ca = Clamp01((a - 0.35f) / 0.65f);  // the contents come in a beat after the bar
    const float tx = bx0 + 36.f, ty0 = by0, ty1 = by1;
    const bool hasText = s.launchText && !s.launchText->empty();
    if (hasText) {
        Text(s.launchText->c_str(), (UINT32)s.launchText->size(), fMedT_.Get(), D2D1::RectF(tx, ty0, bx1full - 14.f, ty1), White(0.96f * ca));
        const int cp = std::clamp(s.launchCaret, 0, (int)s.launchText->size());
        const float cx = tx + TextW(fMedT_.Get(), s.launchText->c_str(), (UINT32)cp);
        brush_->SetColor(White(0.9f * ca));
        dc_->FillRectangle(D2D1::RectF(cx + 0.5f, ty0 + 7.f, cx + 1.7f, ty1 - 7.f), brush_.Get());
    } else {
        Text(L"Search apps, files, or type a command", 37, fMedT_.Get(), D2D1::RectF(tx + 3.f, ty0, bx1full - 14.f, ty1), White(0.34f * ca));
        brush_->SetColor(White(0.9f * ca));
        dc_->FillRectangle(D2D1::RectF(tx, ty0 + 7.f, tx + 1.2f, ty1 - 7.f), brush_.Get());
    }
    const auto* rows = s.launchRows;
    if (!rows || rows->empty()) {
        if (hasText) Text(L"Nothing found", 13, fSmall_.Get(), D2D1::RectF(0, kLnRowY0 + 14.f, w, kLnRowY0 + 34.f), White(0.4f * ca));
        else Text(L"Apps you open from here will show up here", 40, fSmall_.Get(), D2D1::RectF(0, kLnRowY0 + 4.f, w, kLnRowY0 + 24.f), White(0.3f * ca));
        return;
    }
    const int n = (int)rows->size();
    auto rowAlpha = [&](int i) {  // each row eases in a little after the one above
        const float t = Clamp01((std::min(s.launchAge, s.launchPop) - 0.04f * (float)std::min(i, 7)) / 0.16f);
        return ca * t * t * (3.f - 2.f * t);
    };
    auto iconFor = [&](const LaunchRow& r, float cx, float cy, float size, float al) {
        if ((r.kind == 0 || r.kind == 1) && r.icon.iconKey) { DrawAppIcon(r.icon, cx, cy, size, al); return; }
        IconKind ik = IconKind::Controls;
        switch (r.kind) {
            case 0: ik = IconKind::Clipboard; break;           // App without an icon yet
            case 1: ik = IconKind::Shelf; break;               // File
            case 2: ik = IconKind::Copy; break;                // Calc
            case 3: case 4: ik = IconKind::Magnifier; break;   // Web, file search
            case 5:
                ik = r.cmd == 1 ? IconKind::Play : r.cmd == 2 ? IconKind::Next : r.cmd == 3 ? IconKind::Prev
                   : r.cmd == 4 ? IconKind::Volume : r.cmd == 7 ? IconKind::Lyrics : r.cmd == 9 || r.cmd == 11 ? IconKind::Hourglass
                   : r.cmd == 10 ? IconKind::Stopwatch : r.cmd == 12 ? IconKind::Volume : IconKind::Controls;
                break;
            case 7: ik = IconKind::Copy; break;
            default: break;
        }
        DrawIcon(ik, cx, cy, size * 0.78f, White(0.85f * al));
    };

    if (s.launchEmpty) {  // recent apps as tiles
        const int nRec = n;
        const int i0 = std::clamp((int)std::floor(s.launchSel), 0, n - 1), i1 = std::min(i0 + 1, n - 1);
        const float f = Clamp01(s.launchSel - (float)i0);
        const float xa = LnTileX(w, i0, nRec), xb = LnTileX(w, i1, nRec), hx = xa + (xb - xa) * f;
        {
            const D2D1_ROUNDED_RECT hl = D2D1::RoundedRect(D2D1::RectF(hx + 3.f, kLnTileY0, hx + kLnTileW - 3.f, kLnTileY0 + kLnTileH), 12.f, 12.f);
            brush_->SetColor(White(0.07f * ca));
            dc_->FillRoundedRectangle(hl, brush_.Get());
            brush_->SetColor(White(0.14f * ca));
            dc_->DrawRoundedRectangle(hl, brush_.Get(), 1.f);
        }
        Text(L"Recent", 6, fIdleA_.Get(), D2D1::RectF(kLnPadX + 6.f, kLnBarY0 + kLnBarH + 4.f, 120.f, kLnTileY0), White(0.32f * ca));
        for (int i = 0; i < n; ++i) {
            const LaunchRow& r = (*rows)[(size_t)i];
            const float al = rowAlpha(i), sel = std::max(0.f, 1.f - std::fabs(s.launchSel - (float)i));
            const float x = LnTileX(w, i, nRec), cx = x + kLnTileW * 0.5f;
            iconFor(r, cx, kLnTileY0 + 19.f - 1.5f * sel, 28.f, al);
            Text(r.title.c_str(), (UINT32)r.title.size(), fTile_.Get(), D2D1::RectF(x + 2.f, kLnTileY0 + 35.f, x + kLnTileW - 2.f, kLnTileY0 + kLnTileH), White((0.55f + 0.4f * sel) * al));
        }
        return;
    }

    // typed search: up to 7 rows; the list scrolls with the selection (the top row leaves, a new one enters at the bottom)
    const float top = kLnRowY0, bottom = h - 6.f;
    const float selY = top + (s.launchSel - s.launchScroll) * kLnRowH;
    brush_->SetColor(White(0.115f * ca));
    dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(10.f, selY + 1.f, w - 10.f, selY + kLnRowH - 2.f), 11.f, 11.f), brush_.Get());
    dc_->PushAxisAlignedClip(D2D1::RectF(0.f, top - 2.f, w, bottom), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (int i = 0; i < n; ++i) {
        const LaunchRow& r = (*rows)[(size_t)i];
        const float y = top + ((float)i - s.launchScroll) * kLnRowH;
        if (y > bottom || y + kLnRowH < top - 4.f) continue;
        const float al = rowAlpha(i), sel = std::max(0.f, 1.f - std::fabs(s.launchSel - (float)i));
        const float edge = std::min(Clamp01((y - top + 10.f) / 18.f), Clamp01((bottom - y - 6.f) / 18.f));  // rows fade as they leave
        const float shift = (1.f - al) * 6.f;  // rows rise into place
        const float ra = al * edge;
        iconFor(r, 34.f, y + 16.f + shift, 22.f, ra);
        const bool conf = s.launchConfirm == i;
        const std::wstring sub = conf ? std::wstring(L"Press Enter again to confirm") : r.sub;
        const bool showAct = !r.act.empty() && sel > 0.4f;
        float tagW = 0.f;
        if (!r.tag.empty() && !showAct) tagW = TextW(fIdleA_.Get(), r.tag.c_str(), (UINT32)r.tag.size()) + 6.f;
        const float tr = w - 24.f - (tagW > 0.f ? tagW + 8.f : 0.f);  // titles stop before the label
        const float ty = sub.empty() ? 7.f : 2.f;                      // no second line: centre the title
        if (r.kind == 2) {  // a calculation: the answer is the headline
            Text(r.title.c_str(), (UINT32)r.title.size(), fMedT_.Get(), D2D1::RectF(58.f, y + 1.f + shift, w - 24.f, y + 19.f + shift), White(0.98f * ra));
        } else {
            Text(r.title.c_str(), (UINT32)r.title.size(), fHdr_.Get(), D2D1::RectF(58.f, y + ty + shift, tr, y + ty + 16.f + shift), White((0.72f + 0.26f * sel) * ra));
        }
        if (!sub.empty()) Text(sub.c_str(), (UINT32)sub.size(), fIdleA_.Get(), D2D1::RectF(58.f, y + 18.f + shift, tr, y + 32.f + shift), White((conf ? 0.85f : 0.40f) * ra));
        if (tagW > 0.f)
            Text(r.tag.c_str(), (UINT32)r.tag.size(), fIdleA_.Get(), D2D1::RectF(w - 24.f - tagW, y + 9.f + shift, w - 18.f, y + 25.f + shift), White(0.30f * ra));
        if (showAct) {  // Tab: this row's quick actions
            const float tw2 = TextW(fIdleT_.Get(), r.act.c_str(), (UINT32)r.act.size());
            const float cx1 = w - 20.f, cx0 = cx1 - tw2 - 18.f;
            if (r.actOn) {
                brush_->SetColor(White(0.20f * ra * sel));
                dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx0, y + 7.f + shift, cx1, y + 27.f + shift), 10.f, 10.f), brush_.Get());
                Text(r.act.c_str(), (UINT32)r.act.size(), fIdleT_.Get(), D2D1::RectF(cx0 + 9.f, y + 7.f + shift, cx1 - 9.f, y + 27.f + shift), White(0.97f * ra * sel));
            } else {
                Text(r.act.c_str(), (UINT32)r.act.size(), fIdleA_.Get(), D2D1::RectF(cx0 + 9.f, y + 7.f + shift, cx1, y + 27.f + shift), White(0.30f * ra * sel));
            }
        }
    }
    dc_->PopAxisAlignedClip();
}

// ------------------------------------------------------------------ icons
bool Renderer::EnsureGlow() {
    if (glowBrush_) return true;
    if (!dc_) return false;
    const D2D1_GRADIENT_STOP st[3] = {{0.f, D2D1::ColorF(1.f, 0.54f, 0.17f, 1.f)},
                                      {0.45f, D2D1::ColorF(1.f, 0.54f, 0.17f, 0.4f)},
                                      {1.f, D2D1::ColorF(1.f, 0.54f, 0.17f, 0.f)}};
    Ptr<ID2D1GradientStopCollection> coll;
    if (FAILED(dc_->CreateGradientStopCollection(st, 3, &coll))) return false;
    return SUCCEEDED(dc_->CreateRadialGradientBrush(
        D2D1::RadialGradientBrushProperties(D2D1::Point2F(0.f, 0.f), D2D1::Point2F(0.f, 0.f), 40.f, 40.f), coll.Get(), &glowBrush_));
}

bool Renderer::EnsureSpot() {
    if (spotBrush_) return true;
    if (!dc_) return false;
    const D2D1_GRADIENT_STOP st[2] = {{0.f, D2D1::ColorF(1.f, 1.f, 1.f, 1.f)}, {1.f, D2D1::ColorF(1.f, 1.f, 1.f, 0.f)}};
    Ptr<ID2D1GradientStopCollection> coll;
    if (FAILED(dc_->CreateGradientStopCollection(st, 2, &coll))) return false;
    return SUCCEEDED(dc_->CreateRadialGradientBrush(
        D2D1::RadialGradientBrushProperties(D2D1::Point2F(0.f, 0.f), D2D1::Point2F(0.f, 0.f), 95.f, 95.f), coll.Get(), &spotBrush_));
}

// A strip that goes from the pill's matte black (opaque) to clear. toRight: opaque on the right edge.
// The idle clock. Every character sits in a fixed cell (digits are all the same width), so nothing jumps; a digit that
// changes rolls: the old one slides up and fades, the new one rises from below.
// A soft coloured glow (an ellipse that fades to nothing). The brush is rebuilt per call: it is a few microseconds and
// the colour changes with every track.
void Renderer::AccentGlow(float cx, float cy, float rx, float ry, const float* c, float alpha) {
    if (alpha <= 0.004f || !dc_) return;
    const D2D1_GRADIENT_STOP st[3] = {{0.f, D2D1::ColorF(c[0], c[1], c[2], alpha)},
                                      {0.5f, D2D1::ColorF(c[0], c[1], c[2], alpha * 0.36f)},
                                      {1.f, D2D1::ColorF(c[0], c[1], c[2], 0.f)}};
    Ptr<ID2D1GradientStopCollection> coll;
    if (FAILED(dc_->CreateGradientStopCollection(st, 3, &coll))) return;
    Ptr<ID2D1RadialGradientBrush> rb;
    if (FAILED(dc_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0.f, 0.f), rx, ry),
                                              coll.Get(), &rb))) return;
    if (pillGeo_) dc_->PushLayer(D2D1::LayerParameters1(D2D1::RectF(cx - rx, cy - ry, cx + rx, cy + ry), pillGeo_.Get()), nullptr);
    dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), rb.Get());
    if (pillGeo_) dc_->PopLayer();
}

// The light of the thin pill: album colour while music plays, a pale rim when nothing does (so the pill still shows on a dark page),
// the notification light on top when something is unread. Everything stays inside the pill's own box, so it never covers browser tabs.
void Renderer::DrawSliverGlow(const Scene& s, float x0, float w, float h, float r, float strength) {
    if (strength <= 0.01f || w < 8.f || !dc_ || !brush_) return;
    const float m = Clamp01(s.accA);                    // eased: 0 nothing playing .. 1 music with an album colour
    const float n = s.dnd ? 0.f : Clamp01(s.glow);      // unread notification light (silent under Do Not Disturb)
    float c[3] = {1.f, 1.f, 1.f};                       // white by default
    for (int i = 0; i < 3; ++i) c[i] += (s.acc[i] - c[i]) * m;
    const float warm[3] = {1.f, 0.54f, 0.17f};          // the notification light's own colour, when there is no album to borrow
    for (int i = 0; i < 3; ++i) c[i] += (warm[i] - c[i]) * n * (1.f - m);
    float a = 0.50f + 0.28f * m + 0.30f * n;            // music glows a little more than the bare rim, a notification the most
    const float t = s.sinceTrack;                       // a new song: the light swells and settles
    if (m > 0.05f && t < 1.4f) a += 0.35f * m * std::exp(-t * 3.2f);
    a = std::min(a, 1.f) * Clamp01(strength);
    const float cx = x0 + w * 0.5f, by = h;
    const float rx = w * (0.58f + 0.12f * n + (t < 1.4f ? 0.25f * std::exp(-t * 3.f) * m : 0.f)), ry = std::max(h * 1.7f, 6.f);
    const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(x0, -r, x0 + w, h), r, r);
    Ptr<ID2D1RoundedRectangleGeometry> clip;
    const bool clipped = d2dFactory_ && SUCCEEDED(d2dFactory_->CreateRoundedRectangleGeometry(pill, &clip));
    if (clipped) dc_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), clip.Get()), nullptr);
    {   // soft bloom rising from the bottom edge
        const D2D1_GRADIENT_STOP st[3] = {{0.f, D2D1::ColorF(c[0], c[1], c[2], 0.85f * a)}, {0.5f, D2D1::ColorF(c[0], c[1], c[2], 0.30f * a)},
                                          {1.f, D2D1::ColorF(c[0], c[1], c[2], 0.f)}};
        Ptr<ID2D1GradientStopCollection> coll;
        Ptr<ID2D1RadialGradientBrush> gb;
        if (SUCCEEDED(dc_->CreateGradientStopCollection(st, 3, &coll)) &&
            SUCCEEDED(dc_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, by), D2D1::Point2F(0.f, 0.f), rx, ry), coll.Get(), &gb)))
            dc_->FillRectangle(D2D1::RectF(x0, -r, x0 + w, h), gb.Get());
    }
    {   // a fine bright rim along the very edge, fading out towards both ends
        const D2D1_GRADIENT_STOP st[3] = {{0.f, D2D1::ColorF(c[0], c[1], c[2], 0.f)}, {0.5f, D2D1::ColorF(c[0], c[1], c[2], std::min(1.f, 1.1f * a))},
                                          {1.f, D2D1::ColorF(c[0], c[1], c[2], 0.f)}};
        Ptr<ID2D1GradientStopCollection> coll;
        Ptr<ID2D1LinearGradientBrush> lb;
        if (SUCCEEDED(dc_->CreateGradientStopCollection(st, 3, &coll)) &&
            SUCCEEDED(dc_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(x0, 0.f), D2D1::Point2F(x0 + w, 0.f)), coll.Get(), &lb)))
            dc_->FillRectangle(D2D1::RectF(x0, std::max(by - 1.3f, 0.f), x0 + w, by), lb.Get());
    }
    if (clipped) dc_->PopLayer();
}

float Renderer::MeasureToast(const std::wstring& t) {
    if (t.empty() || !dw_ || !fLabel_) return 0.f;
    Ptr<IDWriteTextLayout> lay;
    DWRITE_TEXT_METRICS tm{};
    if (SUCCEEDED(dw_->CreateTextLayout(t.c_str(), (UINT32)t.size(), fLabel_.Get(), 2000.f, 30.f, &lay)) && SUCCEEDED(lay->GetMetrics(&tm)))
        return tm.widthIncludingTrailingWhitespace;
    return 0.f;
}

// One lyric line in the idle pill: a single line if it fits, otherwise split in two halves at the space nearest the middle.
float Renderer::MeasureIdleLyric(const std::wstring& t) {
    if (t.empty() || !dw_ || !fIdleT_) return 0.f;
    Ptr<IDWriteTextLayout> lay;
    DWRITE_TEXT_METRICS tm{};
    if (SUCCEEDED(dw_->CreateTextLayout(t.c_str(), (UINT32)t.size(), fIdleT_.Get(), 2000.f, 30.f, &lay)) && SUCCEEDED(lay->GetMetrics(&tm)))
        return tm.widthIncludingTrailingWhitespace;
    return 0.f;
}

void Renderer::IdleLyricLine(const std::wstring& t, float x0, float x1, float h, float yOff, float a) {
    if (t.empty() || a <= 0.01f || !dw_) return;
    const float avail = x1 - x0;
    auto width = [&](const std::wstring& s, IDWriteTextFormat* f) {
        Ptr<IDWriteTextLayout> lay;
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(dw_->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 2000.f, 30.f, &lay)) && SUCCEEDED(lay->GetMetrics(&tm)))
            return tm.widthIncludingTrailingWhitespace;
        return 0.f;
    };
    if (width(t, fIdleT_.Get()) <= avail) {
        Text(t.c_str(), (UINT32)t.size(), fIdleT_.Get(), D2D1::RectF(x0, yOff, x1, h + yOff), White(0.97f * a));
        return;
    }
    // too long for one line even at the widest pill: words fill the first line to the end, the rest goes on the second
    std::wstring a1, a2;
    {
        size_t pos = 0;
        while (pos < t.size()) {
            size_t e = t.find(L' ', pos);
            if (e == std::wstring::npos) e = t.size();
            const std::wstring cand = t.substr(0, e);
            if (!a1.empty() && width(cand, fIdleL_.Get()) > avail) break;
            a1 = cand;
            pos = e < t.size() ? e + 1 : e;
        }
        a2 = pos < t.size() ? t.substr(pos) : std::wstring();
        while (!a2.empty() && width(a2, fIdleL_.Get()) > avail) {  // never spill outside the pill: end it with "..."
            a2.pop_back();
            while (!a2.empty() && (iswspace(a2.back()) || a2.back() == L'\u2026')) a2.pop_back();
            if (width(a2 + L"\u2026", fIdleL_.Get()) <= avail) { a2 += L"\u2026"; break; }
        }
    }
    Text(a1.c_str(), (UINT32)a1.size(), fIdleL_.Get(), D2D1::RectF(x0, 2.f + yOff, x1, 17.5f + yOff), White(0.97f * a));
    Text(a2.c_str(), (UINT32)a2.size(), fIdleL_.Get(), D2D1::RectF(x0, 16.5f + yOff, x1, 31.f + yOff), White(0.97f * a));
}

void Renderer::EnsureArt(const MediaInfo& m) {
    if (artGen_ != m.artGen || (m.art && !artBmp_)) {
        oldArtBrush_ = artBrush_;  // the previous label stays around for the mid-spin swap
        oldArtW_ = artWCur_;
        artBrush_.Reset();
        artBmp_.Reset();
        artGen_ = m.artGen;
        artWCur_ = m.artW;
        if (m.art && m.artW > 0 && m.artH > 0 && m.art->size() >= (size_t)m.artW * m.artH * 4) {
            D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
            if (SUCCEEDED(dc_->CreateBitmap(D2D1::SizeU((UINT32)m.artW, (UINT32)m.artH), m.art->data(), (UINT32)m.artW * 4, &bp, &artBmp_))) {
                D2D1_BITMAP_BRUSH_PROPERTIES1 bbp = D2D1::BitmapBrushProperties1(
                    D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_INTERPOLATION_MODE_LINEAR);
                dc_->CreateBitmapBrush(artBmp_.Get(), bbp, &artBrush_);
            }
        }
    }
}

void Renderer::DrawVinyl(const MediaInfo& m, float cx, float cy, float R, float deg, float a, float swap) {
    EnsureArt(m);
    const D2D1_POINT_2F c = D2D1::Point2F(cx, cy);
    brush_->SetColor(D2D1::ColorF(0.075f, 0.075f, 0.082f, a));  // the record
    dc_->FillEllipse(D2D1::Ellipse(c, R, R), brush_.Get());
    brush_->SetColor(White(0.11f * a));
    dc_->DrawEllipse(D2D1::Ellipse(c, R - 0.4f, R - 0.4f), brush_.Get(), 0.8f);
    brush_->SetColor(White(0.045f * a));  // grooves
    dc_->DrawEllipse(D2D1::Ellipse(c, R * 0.86f, R * 0.86f), brush_.Get(), 0.6f);
    dc_->DrawEllipse(D2D1::Ellipse(c, R * 0.74f, R * 0.74f), brush_.Get(), 0.6f);
    const float rl = R * 0.56f;  // the label is the album art, turning with the record
    if (swap < 1.f && oldArtBrush_ && oldArtW_ > 0) {  // magic trick: the old label is still showing while the record whirls...
        const float k = 2.f * rl / (float)oldArtW_;
        oldArtBrush_->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(cx - rl, cy - rl) * D2D1::Matrix3x2F::Rotation(deg, c));
        oldArtBrush_->SetOpacity(a);
        dc_->FillEllipse(D2D1::Ellipse(c, rl, rl), oldArtBrush_.Get());
    }
    if (artBrush_ && m.artW > 0) {  // ...and the new one fades in over it at full speed
        const float k = 2.f * rl / (float)m.artW;
        artBrush_->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(cx - rl, cy - rl) * D2D1::Matrix3x2F::Rotation(deg, c));
        artBrush_->SetOpacity(a * (oldArtBrush_ && swap < 1.f ? swap : 1.f));
        dc_->FillEllipse(D2D1::Ellipse(c, rl, rl), artBrush_.Get());
    } else if (!(swap < 1.f && oldArtBrush_)) {
        brush_->SetColor(White(0.2f * a));
        dc_->FillEllipse(D2D1::Ellipse(c, rl, rl), brush_.Get());
    }
    brush_->SetColor(D2D1::ColorF(0.04f, 0.04f, 0.045f, a));  // spindle hole
    dc_->FillEllipse(D2D1::Ellipse(c, 1.5f, 1.5f), brush_.Get());
}

void Renderer::DrawArt(const MediaInfo& m, float x, float y, float size, float radius, float a) {
    EnsureArt(m);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(x, y, x + size, y + size), radius, radius);
    if (artBrush_ && m.artW > 0) {
        const float k = size / (float)m.artW;
        artBrush_->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(x, y));
        artBrush_->SetOpacity(a);
        dc_->FillRoundedRectangle(rr, artBrush_.Get());
    } else {  // no art: a quiet tile with the music note
        brush_->SetColor(White(0.09f * a));
        dc_->FillRoundedRectangle(rr, brush_.Get());
        IconKind kind;
        if (IconForSlide(L"music", kind)) DrawIcon(kind, x + size * 0.5f, y + size * 0.5f, size * 0.42f, White(0.5f * a));
    }
}

// Control Center: system volume, live CPU / RAM, then two rows of switches. White only; a switched-on tile turns solid white.
void Renderer::DrawControlsSlide(const Scene& s, float L, float w, float a) {
    const float pa = Clamp01(s.ctrlPanelA);
    auto centred = [&](const wchar_t* t, float x0, float x1, float y0, float y1, D2D1_COLOR_F col) {  // (the small label format is left-aligned)
        const float tw = TextW(fIdleA_.Get(), t, (UINT32)wcslen(t));
        Text(t, (UINT32)wcslen(t), fIdleA_.Get(), D2D1::RectF((x0 + x1 - tw) * 0.5f, y0, (x0 + x1 + tw) * 0.5f + 2.f, y1), col);
    };
    // volume
    {
        const float x0 = L + kCtrlVolPad, x1 = L + w - kCtrlVolPad, y = kCtrlVolY;
        const bool hs = s.ctrlHover == 101;
        const float lv = s.sysVol < 0.f ? 0.f : (s.sysMuted ? 0.f : Clamp01(s.sysVol));
        DrawIcon(s.sysMuted || s.sysVol <= 0.005f ? IconKind::VolumeMute : IconKind::Volume, L + 36.f, y, 16.f, White((hs ? 1.f : 0.8f) * a * (s.sysVol < 0.f ? 0.4f : 1.f)));
        brush_->SetColor(White(0.13f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y - 3.f, x1, y + 3.f), 3.f, 3.f), brush_.Get());
        const float kx = x0 + (x1 - x0) * lv;
        brush_->SetColor(White((s.ctrlHover == 100 ? 0.98f : 0.88f) * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y - 3.f, std::max(x0 + 6.f, kx), y + 3.f), 3.f, 3.f), brush_.Get());
        brush_->SetColor(White(a));
        const float kr = s.ctrlHover == 100 ? 7.5f : 6.f;
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(std::max(x0 + 3.f, kx), y), kr, kr), brush_.Get());
        if (s.sysVol >= 0.f) {
            wchar_t n[8];
            swprintf_s(n, L"%d", (int)std::lround(lv * 100.f));
            Text(n, (UINT32)wcslen(n), fSmall_.Get(), D2D1::RectF(x1 + 10.f, y - 8.f, x1 + 38.f, y + 10.f), White(0.55f * a));
        }
    }
    // brightness (laptop screens); on a desktop PC the CPU / RAM strip takes this place instead (tap: the apps using the most memory)
    if (s.brightness >= 0.f) {
        const float x0 = L + kCtrlVolPad, x1 = L + w - kCtrlVolPad, y = kCtrlStatsY;
        const float lv = Clamp01(s.brightness);
        const bool hv = s.ctrlHover == 103;
        const float sx = L + 36.f;  // a small sun
        brush_->SetColor(White(0.8f * a));
        dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(sx, y), 3.4f, 3.4f), brush_.Get(), 1.5f);
        for (int k = 0; k < 8; ++k) {
            const float an = (float)k * 0.7853982f, c = std::cos(an), sn = std::sin(an);
            dc_->DrawLine(D2D1::Point2F(sx + c * 5.6f, y + sn * 5.6f), D2D1::Point2F(sx + c * 7.4f, y + sn * 7.4f), brush_.Get(), 1.4f);
        }
        brush_->SetColor(White(0.13f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y - 3.f, x1, y + 3.f), 3.f, 3.f), brush_.Get());
        const float kx = x0 + (x1 - x0) * lv;
        brush_->SetColor(White((hv ? 0.98f : 0.88f) * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y - 3.f, std::max(x0 + 6.f, kx), y + 3.f), 3.f, 3.f), brush_.Get());
        brush_->SetColor(White(a));
        const float kr = hv ? 7.5f : 6.f;
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(std::max(x0 + 3.f, kx), y), kr, kr), brush_.Get());
        wchar_t n[8];
        swprintf_s(n, L"%d", (int)std::lround(lv * 100.f));
        Text(n, (UINT32)wcslen(n), fSmall_.Get(), D2D1::RectF(x1 + 10.f, y - 8.f, x1 + 38.f, y + 10.f), White(0.55f * a));
    } else {
        const float y = kCtrlStatsY, hv = s.ctrlHover == 102 ? 1.f : 0.f;
        const float half = (w - 60.f - 24.f) * 0.5f;
        for (int k = 0; k < 2; ++k) {
            const float x = L + 30.f + k * (half + 24.f);
            const int v = std::clamp(k == 0 ? s.cpuPct : s.ramPct, 0, 100);
            const wchar_t* lab = k == 0 ? L"CPU" : L"RAM";
            Text(lab, 3, fIdleA_.Get(), D2D1::RectF(x, y - 8.f, x + 28.f, y + 8.f), White((0.5f + 0.2f * hv) * a));
            const float bx0 = x + 28.f, bx1 = x + half - 30.f;
            brush_->SetColor(White(0.12f * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx0, y - 1.5f, bx1, y + 1.5f), 1.5f, 1.5f), brush_.Get());
            brush_->SetColor(White((v > 85 ? 1.f : 0.75f) * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx0, y - 1.5f, bx0 + std::max(3.f, (bx1 - bx0) * (float)v / 100.f), y + 1.5f), 1.5f, 1.5f), brush_.Get());
            wchar_t n[8];
            swprintf_s(n, L"%d%%", v);
            Text(n, (UINT32)wcslen(n), fIdleA_.Get(), D2D1::RectF(bx1 + 4.f, y - 8.f, x + half + 2.f, y + 8.f), White(0.7f * a));
        }
    }
    // switches
    struct T { IconKind icon; std::wstring label; bool dim; };
    static const wchar_t* kModes[4] = {L"Eco", L"Balanced", L"Better", L"Best"};
    wchar_t batt[12] = L"AC";
    if (s.battPct >= 0) swprintf_s(batt, L"%d%%", s.battPct);
    const T tiles[kCtrlTiles] = {
        {IconKind::Mic, s.micMuted == 1 ? L"Muted" : L"Mic", s.micMuted < 0},
        {IconKind::Gamepad, L"Game", false},
        {IconKind::Cup, L"Awake", false},
        {IconKind::Wifi, L"Wi-Fi", false},
        {IconKind::Bluetooth, L"Bluetooth", false},
        {IconKind::Hotspot, L"Hotspot", s.hotspot < 0},
        {IconKind::Airplane, L"Airplane", false},
        {IconKind::Headphones, L"Output", false},
        {s.battCharging ? IconKind::BatteryBolt : IconKind::Battery, batt, s.battPct < 0},
        {IconKind::Captions, L"Captions", false},
        {IconKind::Cast, L"Cast", false},
        {IconKind::Chip, L"Apps", false},
    };
    const float ta = a * (1.f - pa);
    if (ta > 0.01f)
        for (int i = 0; i < kCtrlTiles; ++i) {
            const float x = L + CtrlTileX(w, i % kCtrlCols), y = CtrlTileY(i / kCtrlCols);
            const bool hv = s.ctrlHover == i, on = (s.ctrlOn >> i) & 1u;
            const float da = tiles[i].dim ? 0.4f : 1.f;
            brush_->SetColor(White((on ? 0.93f : (hv ? 0.15f : 0.075f)) * ta * (tiles[i].dim ? 0.6f : 1.f)));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y, x + kCtrlTileW, y + kCtrlTileH), 11.f, 11.f), brush_.Get());
            const D2D1_COLOR_F ic = on ? D2D1::ColorF(0.06f, 0.06f, 0.07f, ta) : White(0.9f * ta * da);
            const float icx = x + kCtrlTileW * 0.5f, icy = y + 10.f;
            DrawIcon(tiles[i].icon, icx, icy, 14.f, ic);
            if (i == 0 && s.micMuted == 1) {  // a slash through the mic
                brush_->SetColor(ic);
                dc_->DrawLine(D2D1::Point2F(icx - 6.f, icy - 6.f), D2D1::Point2F(icx + 6.f, icy + 6.f), brush_.Get(), 1.5f);
            }
            centred(tiles[i].label.c_str(), x, x + kCtrlTileW, y + 18.f, y + 31.f, on ? D2D1::ColorF(0.1f, 0.1f, 0.11f, 0.85f * ta) : White(0.55f * ta * da));
        }
    // the apps using the most memory: a Close button asks the app to close (it may ask to save), after a second tap
    if (pa > 0.01f) {
        const float qa = a * pa;
        wchar_t hd[64];
        swprintf_s(hd, L"CPU %d%%   RAM %d%%   \u00B7   most memory", std::clamp(s.cpuPct, 0, 100), std::clamp(s.ramPct, 0, 100));
        Text(hd, (UINT32)wcslen(hd), fIdleA_.Get(), D2D1::RectF(L + 30.f, 72.f, L + w - 30.f, 87.f), White(0.55f * qa));
        const size_t n = s.ctrlApps ? s.ctrlApps->size() : 0;
        if (!n) Text(L"No open apps found", 18, fSmall_.Get(), D2D1::RectF(L, 100.f, L + w, 125.f), White(0.45f * qa));
        for (size_t i = 0; i < n && i < 3; ++i) {
            const CtrlApp& ap = (*s.ctrlApps)[i];
            const float y = kCtrlAppY0 + (float)i * kCtrlAppStep;
            const bool hv = s.ctrlHover == 200 + (int)i, sure = s.ctrlConfirm == (int)i;
            brush_->SetColor(White(0.06f * qa));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(L + 26.f, y, L + w - 26.f, y + 17.f), 8.5f, 8.5f), brush_.Get());
            Text(ap.name.c_str(), (UINT32)ap.name.size(), fIdleA_.Get(), D2D1::RectF(L + 36.f, y + 1.f, L + w * 0.5f + 20.f, y + 16.f), White(0.9f * qa));
            wchar_t m[24];
            if (ap.mb >= 1024) swprintf_s(m, L"%.1f GB", (double)ap.mb / 1024.0); else swprintf_s(m, L"%u MB", ap.mb);
            Text(m, (UINT32)wcslen(m), fIdleA_.Get(), D2D1::RectF(L + w * 0.5f + 20.f, y + 1.f, L + w - 98.f, y + 16.f), White(0.55f * qa));
            const float cx0 = L + w - 90.f, cx1 = L + w - 32.f;
            brush_->SetColor(White((sure ? 0.93f : (hv ? 0.22f : 0.12f)) * qa));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx0, y + 2.f, cx1, y + 15.f), 6.5f, 6.5f), brush_.Get());
            const wchar_t* lab = sure ? L"Sure?" : L"Close";
            centred(lab, cx0, cx1, y + 2.f, y + 15.f, sure ? D2D1::ColorF(0.1f, 0.1f, 0.11f, 0.9f * qa) : White(0.85f * qa));
        }
    }
}

void Renderer::DrawTimerSlide(const Scene& s, float L, float w, float a) {
    const float cx = L + w * 0.5f;
    const bool sw = s.tmMode == 1;
    // Timer | Stopwatch | Focus switch: one highlight glides between the modes
    {
        const float x0 = cx - kTmSegW * 0.5f, x1 = cx + kTmSegW * 0.5f, y0 = kTmSegCy - kTmSegH * 0.5f, y1 = kTmSegCy + kTmSegH * 0.5f;
        const float cw = kTmSegW / 3.f;
        brush_->SetColor(White(0.08f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x1, y1), 11.f, 11.f), brush_.Get());
        const float hx = x0 + cw * std::clamp(s.tmSegPos, 0.f, 2.f);
        brush_->SetColor(White(0.17f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(hx + 2.f, y0 + 2.f, hx + cw - 2.f, y1 - 2.f), 9.f, 9.f), brush_.Get());
        static const wchar_t* names[3] = {L"Timer", L"Stopwatch", L"Focus"};
        for (int i = 0; i < 3; ++i) {
            const float on = 1.f - std::min(1.f, std::fabs(s.tmSegPos - (float)i));
            Text(names[i], (UINT32)wcslen(names[i]), fSmall_.Get(), D2D1::RectF(x0 + cw * i, y0, x0 + cw * (i + 1), y1), White((0.5f + 0.45f * on) * a));
        }
    }
    // digits; a finished timer pulses once
    if (s.tmText && !s.tmText->empty()) {
        const float da = a * (s.tmStarted || s.tmRunning ? 1.f : 0.78f);
        if (s.tmDone > 0.02f) AccentGlow(cx, (kTmDigY0 + kTmDigY1) * 0.5f, 120.f, 40.f, s.acc, 0.35f * s.tmDone * a);
        DrawClock(L, L + w, kTmDigY0, kTmDigY1, *s.tmText, std::wstring(), 1.f, s.tmEditing ? a : da, fClock_.Get(), bigDigitW_, bigColonW_, 14.f);
        if (s.tmEditing) {  // typing: a soft underline and a hint
            brush_->SetColor(White(0.55f * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 70.f, kTmDigY1 + 2.f, cx + 70.f, kTmDigY1 + 3.5f), 1.f, 1.f), brush_.Get());
        }
    }
    // presets while a timer is idle; progress bar once it runs (or is paused); nothing for the stopwatch
    if (s.tmEditing) {
        Text(L"Type the time, Enter to set", 27, fSmall_.Get(), D2D1::RectF(L, kTmRowY - 10.f, L + w, kTmRowY + 10.f), White(0.5f * a));
    } else if (s.tmMode == 0 && !s.tmStarted && !s.tmRunning) {
        for (int i = 0; i < 4; ++i) {
            const float x0 = L + TmChipX(w, i), x1 = x0 + kTmChipW, y0 = kTmRowY - kTmChipH * 0.5f, y1 = kTmRowY + kTmChipH * 0.5f;
            const bool on = s.tmPreset == i;
            brush_->SetColor(White((on ? 0.20f : 0.08f) * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x1, y1), 10.f, 10.f), brush_.Get());
            wchar_t b[8];
            swprintf_s(b, L"%dm", kTmPresets[i]);
            Text(b, (UINT32)wcslen(b), fSmall_.Get(), D2D1::RectF(x0, y0, x1, y1), White((on ? 0.98f : 0.6f) * a));
        }
    } else if (s.tmMode == 2) {  // Focus: a thin progress line, then the block name with one dot per round
        const float x0 = cx - 104.f, x1 = cx + 104.f, by = kTmRowY - 8.f;
        brush_->SetColor(White(0.12f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, by - 1.5f, x1, by + 1.5f), 1.5f, 1.5f), brush_.Get());
        brush_->SetColor(White(0.9f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, by - 1.5f, x0 + (x1 - x0) * Clamp01(1.f - s.tmFrac), by + 1.5f), 1.5f, 1.5f), brush_.Get());
        const wchar_t* lab = s.focusPhase == 0 ? L"Focus" : s.focusPhase == 1 ? L"Break" : L"Long break";
        Text(lab, (UINT32)wcslen(lab), fSmall_.Get(), D2D1::RectF(cx - 96.f, kTmRowY + 2.f, cx - 6.f, kTmRowY + 20.f), White(0.78f * a));
        for (int i = 0; i < 4; ++i) {
            const float dx = cx + 12.f + i * 14.f, dy = kTmRowY + 11.f;
            const bool done = i < s.focusRound - 1 || (i == s.focusRound - 1 && s.focusPhase != 0), cur = i == s.focusRound - 1 && s.focusPhase == 0;
            if (done) {
                brush_->SetColor(White(0.85f * a));
                dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dx, dy), 3.2f, 3.2f), brush_.Get());
            } else {
                brush_->SetColor(White((cur ? 0.95f : 0.30f) * a));
                dc_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(dx, dy), cur ? 3.6f : 3.f, cur ? 3.6f : 3.f), brush_.Get(), cur ? 1.5f : 1.f);
            }
        }
    } else if (!sw) {
        const float x0 = cx - 120.f, x1 = cx + 120.f;
        brush_->SetColor(White(0.14f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, kTmRowY - 2.f, x1, kTmRowY + 2.f), 2.f, 2.f), brush_.Get());
        brush_->SetColor(White(0.88f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, kTmRowY - 2.f, x0 + (x1 - x0) * Clamp01(s.tmFrac), kTmRowY + 2.f), 2.f, 2.f), brush_.Get());
    }
    // controls: reset, play / pause, +1 min
    const bool canReset = s.tmStarted || s.tmRunning;
    auto pill = [&](int i, const wchar_t* label, float al) {
        const float x = L + TmCtlX(w, i);
        brush_->SetColor(White(0.09f * al));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x - 30.f, kTmCtlY - 12.f, x + 30.f, kTmCtlY + 12.f), 12.f, 12.f), brush_.Get());
        Text(label, (UINT32)wcslen(label), fSmall_.Get(), D2D1::RectF(x - 30.f, kTmCtlY - 12.f, x + 30.f, kTmCtlY + 12.f), White(0.85f * al));
    };
    pill(0, L"Reset", a * (canReset || s.tmMode == 2 ? 1.f : 0.35f));
    if (s.tmMode == 0) pill(2, L"+1 min", a);
    else if (s.tmMode == 2) pill(2, L"Skip", a);
    if (s.tmRunning) { const float wh[3] = {1.f, 1.f, 1.f}; AccentGlow(cx, kTmCtlY, 30.f, 22.f, wh, 0.10f * a); }  // a quiet halo while it counts
    brush_->SetColor(White(0.95f * a));
    dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, kTmCtlY), 16.f, 16.f), brush_.Get());
    DrawIcon(s.tmRunning ? IconKind::Pause : IconKind::Play, cx + (s.tmRunning ? 0.f : 1.f), kTmCtlY, 17.f, D2D1::ColorF(0.06f, 0.06f, 0.07f, a));
}

static std::wstring FmtTime(int64_t ms) {
    const int64_t t = std::max<int64_t>(0, ms / 1000);
    wchar_t b[24];
    if (t >= 3600) swprintf_s(b, L"%lld:%02lld:%02lld", t / 3600, (t / 60) % 60, t % 60);
    else swprintf_s(b, L"%lld:%02lld", t / 60, t % 60);
    return b;
}

void Renderer::DrawMusicSlide(const Scene& s, float L, float w, float a) {
    const MediaInfo& m = *s.media;
    const float pw = PlayerW(s.lyrA);  // the player column; the lyrics panel takes the rest of the pill
    if (s.accA > 0.01f) {  // the album's colour: a wash from the art's corner and a halo behind it, kept subtle
        AccentGlow(L + kMedArtX + kMedArtS * 0.5f, 60.f, 250.f, 150.f, s.acc, 0.17f * s.accA * a);
        AccentGlow(L + kMedArtX + kMedArtS * 0.5f, kMedArtY + kMedArtS * 0.5f, 78.f + 14.f * Clamp01(s.trackPulse), 70.f, s.acc, (0.34f + 0.3f * Clamp01(s.trackPulse)) * s.accA * a);
    }
    const float art = kMedArtS - 8.f * Clamp01(s.lyrA);
    EnsureArt(m);
    {
        const float ax = L + kMedArtX, ay = kMedArtY + (kMedArtS - art) * 0.5f;
        const float p = Clamp01(s.sinceTrack / 0.55f);
        if (p < 1.f && oldArtBrush_ && oldArtW_ > 0) {  // magic trick: the cover flips like a card and shows the new one on its back
            const bool showOld = p < 0.5f;
            const float sx = std::max(0.02f, std::fabs(std::cos(p * 3.14159265f))), cx = ax + art * 0.5f, cy = ay + art * 0.5f;
            D2D1_MATRIX_3X2_F tf;
            dc_->GetTransform(&tf);
            dc_->SetTransform(D2D1::Matrix3x2F::Scale(sx, 1.f, D2D1::Point2F(cx, cy)) * tf);
            ID2D1BitmapBrush1* b = showOld ? oldArtBrush_.Get() : artBrush_.Get();
            const int bw = showOld ? oldArtW_ : m.artW;
            if (b && bw > 0) {
                const float k = art / (float)bw;
                b->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(ax, ay));
                b->SetOpacity(a);
                dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(ax, ay, ax + art, ay + art), 13.f, 13.f), b);
            } else {
                DrawArt(m, ax, ay, art, 13.f, a);
            }
            dc_->SetTransform(tf);
        } else {
            DrawArt(m, ax, ay, art, 13.f, a);
        }
    }
    const float tx0 = L + kMedTextX - 6.f * Clamp01(s.lyrA), tx1 = L + pw - 48.f;  // title row: clear of the bell
    {   // track change: the old words rise out, the new ones rise in
        const float tr = Clamp01(s.trackRoll), te = 1.f - (1.f - tr) * (1.f - tr) * (1.f - tr);
        const bool rolling = tr < 1.f && s.prevTitle && !s.prevTitle->empty();
        dc_->PushAxisAlignedClip(D2D1::RectF(tx0 - 2.f, 18.f, tx1 + 2.f, 76.f), D2D1_ANTIALIAS_MODE_ALIASED);
        if (rolling) {
            const float o = -te * 14.f, pa = a * (1.f - te);
            Text(s.prevTitle->c_str(), (UINT32)s.prevTitle->size(), fMedT_.Get(), D2D1::RectF(tx0, 22.f + o, tx1, 46.f + o), White(0.96f * pa));
            if (s.prevArtist && !s.prevArtist->empty())
                Text(s.prevArtist->c_str(), (UINT32)s.prevArtist->size(), fRow_.Get(), D2D1::RectF(tx0, 46.f + o, L + pw - 92.f, 72.f + o), White(0.55f * pa));
        }
        const float o2 = rolling ? (1.f - te) * 14.f : 0.f, na = rolling ? a * te : a;
        Text(m.title.c_str(), (UINT32)m.title.size(), fMedT_.Get(), D2D1::RectF(tx0, 22.f + o2, tx1, 46.f + o2), White(0.96f * na));
        if (!m.artist.empty())
            Text(m.artist.c_str(), (UINT32)m.artist.size(), fRow_.Get(), D2D1::RectF(tx0, 46.f + o2, L + pw - 92.f, 72.f + o2), White(0.55f * na));
        dc_->PopAxisAlignedClip();
    }
    if (s.srcs && s.srcs->size() > 1) {  // the open players: tap one to show it, tap its glyph to play/pause it
        const int n = (int)std::min<size_t>(3, s.srcs->size());
        const float wd = MediaSrcW(pw, n);
        for (int i = 0; i < n; ++i) {
            const MediaSource& sc = (*s.srcs)[(size_t)i];
            const float x0 = L + MediaSrcX(pw, n, i), y0 = kMedSrcY, y1 = kMedSrcY + kMedSrcH;
            brush_->SetColor(White((sc.selected ? 0.17f : 0.07f) * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x0 + wd, y1), 8.5f, 8.5f), brush_.Get());
            Text(sc.app.c_str(), (UINT32)sc.app.size(), fIdleA_.Get(), D2D1::RectF(x0 + 9.f, y0 + 1.f, x0 + wd - 22.f, y1), White((sc.selected ? 0.95f : 0.6f) * a));
            DrawIcon(sc.playing ? IconKind::Pause : IconKind::Play, x0 + wd - 12.f, (y0 + y1) * 0.5f, 9.f, White((sc.playing ? 0.95f : 0.7f) * a));
        }
    }
    // progress
    const float bx0 = L + MediaBarX0(), bx1 = L + MediaBarX1(pw), by = kMedBarY;
    brush_->SetColor(White(0.16f * a));
    dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx0, by - 2.f, bx1, by + 2.f), 2.f, 2.f), brush_.Get());
    if (m.durMs > 0) {
        const float f = Clamp01((float)s.mediaPosMs / (float)m.durMs);
        brush_->SetColor(White(0.88f * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bx0, by - 2.f, bx0 + (bx1 - bx0) * f, by + 2.f), 2.f, 2.f), brush_.Get());
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx0 + (bx1 - bx0) * f, by), 4.f, 4.f), brush_.Get());
        const std::wstring e = FmtTime(s.mediaPosMs), r = L"-" + FmtTime(m.durMs - s.mediaPosMs);
        Text(e.c_str(), (UINT32)e.size(), fSmall_.Get(), D2D1::RectF(L + 14.f, by - 9.f, L + MediaBarX0() - 4.f, by + 9.f), White(0.5f * a));
        Text(r.c_str(), (UINT32)r.size(), fSmall_.Get(), D2D1::RectF(L + pw - MediaBarX0() + 4.f, by - 9.f, L + pw - 14.f, by + 9.f), White(0.5f * a));
    }
    // core row (shuffle prev PLAY next repeat); the volume slider replaces it. Lyrics + volume sit on the artist row.
    const float va = Clamp01(s.mediaVolA), mid = a * (1.f - va), cy = kMedCtlY;
    auto X = [&](int i) { return L + MediaCtlX(pw, i); };
    if (mid > 0.01f) {
        DrawIcon(IconKind::Shuffle, X(1), cy, 17.f, White((m.canShuffle ? (m.shuffle ? 1.f : 0.5f) : 0.2f) * mid));
        DrawIcon(IconKind::Prev, X(2), cy, 18.f, White((m.canPrev ? 0.9f : 0.28f) * mid));
        DrawIcon(m.playing ? IconKind::Pause : IconKind::Play, X(3), cy, 24.f, White((m.canPlay ? 1.f : 0.3f) * mid));
        DrawIcon(IconKind::Next, X(4), cy, 18.f, White((m.canNext ? 0.9f : 0.28f) * mid));
        DrawIcon(IconKind::Repeat, X(5), cy, 17.f, White((m.canRepeat ? (m.repeat ? 1.f : 0.5f) : 0.2f) * mid));
        if (m.repeat == 1)  // repeat one: a small 1 in the loop
            Text(L"1", 1, fSmall_.Get(), D2D1::RectF(X(5) - 6.f, cy - 7.f, X(5) + 6.f, cy + 7.f), White(0.95f * mid));
    }
    DrawIcon(IconKind::Lyrics, X(0), kMedAuxY, 15.f, White((0.5f + 0.5f * Clamp01(s.lyrA)) * a));
    const bool known = s.mediaVol >= 0.f;
    {   // the speaker: waves fold away into the slashed one (and back), with a small squeeze
        const float mt = Clamp01(s.muteA), sq = 1.f - 0.14f * std::sin(mt * 3.14159265f);
        const float al = (known ? (va > 0.5f ? 1.f : 0.6f) : 0.2f) * a;
        DrawIcon(IconKind::Volume, X(6), kMedAuxY, 15.f * sq, White(al * (1.f - mt)));
        DrawIcon(IconKind::VolumeMute, X(6), kMedAuxY, 15.f * sq, White(al * mt));
    }
    if (va > 0.01f && known) {
        const float v0 = L + VolTrackX0(pw), v1 = L + VolX1(pw), f = Clamp01(s.mediaVol), ka = a * va;
        {   // mute switch, left end: same fold-away
            const float mt = Clamp01(s.muteA), sq = 1.f - 0.16f * std::sin(mt * 3.14159265f);
            DrawIcon(IconKind::Volume, L + VolX0(pw) + 10.f, cy, 16.f * sq, White(0.7f * ka * (1.f - mt)));
            DrawIcon(IconKind::VolumeMute, L + VolX0(pw) + 10.f, cy, 16.f * sq, White(1.f * ka * mt));
        }
        brush_->SetColor(White(0.16f * ka));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(v0, cy - 2.5f, v1, cy + 2.5f), 2.5f, 2.5f), brush_.Get());
        brush_->SetColor(White(0.88f * ka));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(v0, cy - 2.5f, v0 + (v1 - v0) * f, cy + 2.5f), 2.5f, 2.5f), brush_.Get());
        dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(v0 + (v1 - v0) * f, cy), 5.f, 5.f), brush_.Get());
    }

    // ---- lyrics panel, beside the player
    const float la = Clamp01(s.lyrA) * a;
    if (la > 0.02f) {
        const float px0 = L + LyricsX0(pw), px1 = L + LyricsX1(w), pwid = px1 - px0;
        if (pwid > 40.f) {
            brush_->SetColor(White(0.07f * la));
            dc_->FillRectangle(D2D1::RectF(L + pw + 4.f, 18.f, L + pw + 5.f, kExpH - 22.f), brush_.Get());
            D2D1::Matrix3x2F baseXf = D2D1::Matrix3x2F::Identity();
            dc_->GetTransform(&baseXf);
            dc_->PushAxisAlignedClip(D2D1::RectF(px0 - 2.f, 12.f, px1 + 2.f, 140.f), D2D1_ANTIALIAS_MODE_ALIASED);
            if (s.lyrState == LyricsState::Ready && s.lyrics && !s.lyrics->empty()) {
                const int n = (int)s.lyrics->size();
                const int c = (int)std::floor(s.lyrScroll + 0.5f);
                for (int j = c - 3; j <= c + 3; ++j) {
                    if (j < 0 || j >= n) continue;
                    const float dist = std::fabs((float)j - s.lyrScroll);
                    const float al = std::pow(std::max(0.f, 1.f - dist * 0.30f), 1.5f);
                    if (al < 0.03f) continue;
                    const float yc = kLyrCy + ((float)j - s.lyrScroll) * kLyrRow;
                    const std::wstring& t = (*s.lyrics)[(size_t)j].text;
                    Ptr<IDWriteTextLayout> lay;
                    if (!dw_ || FAILED(dw_->CreateTextLayout(t.c_str(), (UINT32)t.size(), fLyric_.Get(), 3000.f, 30.f, &lay))) continue;
                    DWRITE_TEXT_METRICS tm{};
                    lay->GetMetrics(&tm);
                    const float grow = 1.f + 0.13f * std::max(0.f, 1.f - dist);          // the current line is a little bigger
                    const float fit = std::min(1.f, pwid / std::max(1.f, tm.widthIncludingTrailingWhitespace * grow));
                    const float k = grow * fit;
                    dc_->SetTransform(D2D1::Matrix3x2F::Scale(k, k, D2D1::Point2F(px0, yc)) * baseXf);
                    brush_->SetColor(White(la * (dist < 0.5f ? 1.f : 0.62f) * al));
                    dc_->DrawTextLayout(D2D1::Point2F(px0, yc - tm.height * 0.5f), lay.Get(), brush_.Get());
                }
                dc_->SetTransform(baseXf);
            } else {
                const wchar_t* msg = s.lyrState == LyricsState::Loading ? L"Finding lyrics\u2026"
                                   : s.lyrState == LyricsState::Unsynced ? L"This track only has unsynced lyrics"
                                                                         : L"No lyrics found";
                Text(msg, (UINT32)wcslen(msg), fSmall_.Get(), D2D1::RectF(px0, kLyrCy - 12.f, px1, kLyrCy + 12.f), White(0.45f * la));
            }
            dc_->PopAxisAlignedClip();
        }
    }
}

void Renderer::DrawClock(float x0, float x1, float y0, float y1, const std::wstring& cur, const std::wstring& prev, float roll, float a,
                         IDWriteTextFormat* font, float& digitW, float& colonW, float rollPx) {
    if (!dw_ || !font) return;
    auto measure = [&](wchar_t ch) {
        const wchar_t s[2] = {ch, 0};
        Ptr<IDWriteTextLayout> l;
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(dw_->CreateTextLayout(s, 1, font, 100.f, 60.f, &l)) && SUCCEEDED(l->GetMetrics(&tm))) return tm.widthIncludingTrailingWhitespace;
        return 8.f;
    };
    if (digitW <= 0.f) {
        digitW = std::max(measure(L'0'), measure(L'8'));
        colonW = measure(L':');
    }
    float total = 0.f;
    for (wchar_t c : cur) total += iswdigit(c) ? digitW : colonW;
    float x = (x0 + x1) * 0.5f - total * 0.5f;
    const float e = 1.f - (1.f - Clamp01(roll)) * (1.f - Clamp01(roll)) * (1.f - Clamp01(roll));  // ease out
    for (size_t i = 0; i < cur.size(); ++i) {
        const wchar_t c = cur[i];
        const float cw = iswdigit(c) ? digitW : colonW;
        const bool changed = roll < 1.f && i < prev.size() && prev[i] != c;
        if (changed) {
            const wchar_t o = prev[i];
            Text(&o, 1, font, D2D1::RectF(x, y0 - e * rollPx, x + cw, y1 - e * rollPx), White(0.92f * a * (1.f - e)));
            Text(&c, 1, font, D2D1::RectF(x, y0 + (1.f - e) * rollPx, x + cw, y1 + (1.f - e) * rollPx), White(0.92f * a * e));
        } else {
            Text(&c, 1, font, D2D1::RectF(x, y0, x + cw, y1), White(0.92f * a));
        }
        x += cw;
    }
}

bool Renderer::EnsureFade() {
    if (fadeBrush_) return true;
    if (!dc_) return false;
    const D2D1_GRADIENT_STOP st[2] = {{0.f, D2D1::ColorF(0.039f, 0.039f, 0.043f, 0.f)}, {1.f, D2D1::ColorF(0.039f, 0.039f, 0.043f, 1.f)}};
    Ptr<ID2D1GradientStopCollection> coll;
    if (FAILED(dc_->CreateGradientStopCollection(st, 2, &coll))) return false;
    return SUCCEEDED(dc_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.f, 0.f), D2D1::Point2F(1.f, 0.f)),
                                                    coll.Get(), &fadeBrush_));
}

void Renderer::EdgeFade(float x0, float x1, float y0, float y1, bool toRight, float a) {
    if (x1 - x0 < 1.f || a <= 0.01f || !EnsureFade()) return;
    fadeBrush_->SetStartPoint(D2D1::Point2F(toRight ? x0 : x1, 0.f));
    fadeBrush_->SetEndPoint(D2D1::Point2F(toRight ? x1 : x0, 0.f));
    fadeBrush_->SetOpacity(Clamp01(a));
    dc_->FillRectangle(D2D1::RectF(x0, y0, x1, y1), fadeBrush_.Get());
}

void Renderer::EdgeFadeV(float x0, float x1, float y0, float y1, bool toBottom, float a) {
    if (y1 - y0 < 1.f || a <= 0.01f || !EnsureFade()) return;
    fadeBrush_->SetStartPoint(D2D1::Point2F(0.f, toBottom ? y0 : y1));
    fadeBrush_->SetEndPoint(D2D1::Point2F(0.f, toBottom ? y1 : y0));
    fadeBrush_->SetOpacity(Clamp01(a));
    dc_->FillRectangle(D2D1::RectF(x0, y0, x1, y1), fadeBrush_.Get());
}

// Dashed stroke whose pattern is shifted by time (about 14 px/s). One style per offset step, created on demand.
ID2D1StrokeStyle* Renderer::DashStyle(float timeSec) {
    constexpr int N = 20;
    constexpr float period = 8.4f;  // dash + gap, in stroke widths
    const float ph = std::fmod(timeSec * 11.7f, period);
    const int i = std::clamp((int)(ph / period * (float)N), 0, N - 1);
    if (!dashStyle_[i] && d2dFactory_) {
        const float dashes[2] = {4.2f, 4.2f};
        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10.f, D2D1_DASH_STYLE_CUSTOM,
            (float)i / (float)N * period);
        d2dFactory_->CreateStrokeStyle(sp, dashes, 2, &dashStyle_[i]);
    }
    return dashStyle_[i].Get();
}

void Renderer::DrawIcon(IconKind kind, float cx, float cy, float size, D2D1_COLOR_F color, float strokeScale, float rot, float ox, float oy) {
    const int ix = (int)kind;
    if (ix < 0 || ix >= kIconKinds || !dc_ || !d2dFactory_) return;
    if (!iconGeo_[ix] && FAILED(BuildIconGeometry(d2dFactory_.Get(), kind, &iconGeo_[ix]))) return;
    if (!iconStroke_) {
        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                          D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_SOLID, 0.f);
        d2dFactory_->CreateStrokeStyle(sp, nullptr, 0, &iconStroke_);
    }
    const float sc = size / 24.f;
    D2D1_MATRIX_3X2_F saved;
    dc_->GetTransform(&saved);
    const float pxs = dpi_ / 96.f;
    const float strokeW = std::max(kIconStroke * strokeScale, 1.3f / (pxs * sc));  // never thinner than ~1.3 device pixels
    // Move the pivot (ox, oy) to the origin, rotate, scale, then put the icon's centre at (cx, cy).
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(-ox, -oy) * D2D1::Matrix3x2F::Rotation(rot * 57.29578f) *
                      D2D1::Matrix3x2F::Scale(sc, sc) *
                      D2D1::Matrix3x2F::Translation(cx + (ox - 12.f) * sc, cy + (oy - 12.f) * sc) * saved);
    brush_->SetColor(color);
    dc_->DrawGeometry(iconGeo_[ix].Get(), brush_.Get(), strokeW, iconStroke_.Get());
    dc_->SetTransform(saved);
}

// ------------------------------------------------------------------ File Dock
namespace {
std::wstring FormatSize(const ShelfItem& it) {
    if (it.isDir) return L"Folder";
    wchar_t b[32];
    const double v = (double)it.size;
    if (v < 1024.0) swprintf_s(b, L"%u B", (unsigned)it.size);
    else if (v < 1024.0 * 1024.0) swprintf_s(b, L"%.0f KB", v / 1024.0);
    else if (v < 1024.0 * 1024.0 * 1024.0) swprintf_s(b, L"%.1f MB", v / (1024.0 * 1024.0));
    else swprintf_s(b, L"%.2f GB", v / (1024.0 * 1024.0 * 1024.0));
    return b;
}
}  // namespace

ID2D1Bitmap1* Renderer::Icon(const ShelfItem& it) {
    if (it.icon.empty() || it.iconPx <= 0) return nullptr;
    auto f = icons_.find(it.id);
    if (f != icons_.end() && f->second.px == it.iconPx) return f->second.bmp.Get();
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    Ptr<ID2D1Bitmap1> b;
    if (FAILED(dc_->CreateBitmap(D2D1::SizeU((UINT32)it.iconPx, (UINT32)it.iconPx), it.icon.data(),
                                 (UINT32)it.iconPx * 4, &bp, &b)))
        return nullptr;
    IconEntry& e = icons_[it.id];
    e.px = it.iconPx;
    e.bmp = b;
    return e.bmp.Get();
}

ID2D1Bitmap1* Renderer::ClipThumb(const ClipEntry& e) {
    if (!e.image || e.thumb.empty() || e.tw <= 0 || e.th <= 0) return nullptr;
    auto f = clipThumbs_.find(e.id);
    if (f != clipThumbs_.end()) return f->second.Get();
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    Ptr<ID2D1Bitmap1> b;
    dc_->CreateBitmap(D2D1::SizeU((UINT32)e.tw, (UINT32)e.th), e.thumb.data(), (UINT32)e.tw * 4, &bp, &b);
    return clipThumbs_.emplace(e.id, b).first->second.Get();
}

void Renderer::PruneClipThumbs(const std::vector<ClipEntry>& clips) {
    if (clipThumbs_.size() <= clips.size()) return;
    for (auto it = clipThumbs_.begin(); it != clipThumbs_.end();) {
        const uint32_t id = it->first;
        const bool live = std::any_of(clips.begin(), clips.end(), [id](const ClipEntry& c) { return c.id == id; });
        it = live ? std::next(it) : clipThumbs_.erase(it);
    }
}

void Renderer::DrawAppIcon(const NotifLine& n, float cx, float cy, float size, float alpha) {
    if (!n.iconKey || !n.icon || n.icon->size() != 32u * 32u || alpha <= 0.01f) return;
    auto f = appIcons_.find(n.iconKey);
    if (f == appIcons_.end()) {
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
        Ptr<ID2D1Bitmap1> b;
        dc_->CreateBitmap(D2D1::SizeU(32, 32), n.icon->data(), 32 * 4, &bp, &b);  // a failure caches null: no retry per frame
        f = appIcons_.emplace(n.iconKey, b).first;
    }
    if (!f->second) return;
    const float r = size * 0.5f;
    dc_->DrawBitmap(f->second.Get(), D2D1::RectF(cx - r, cy - r, cx + r, cy + r), alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
}

void Renderer::PruneIcons(const std::vector<ShelfItem>& items) {
    if (icons_.size() <= items.size()) return;
    for (auto it = icons_.begin(); it != icons_.end();) {
        const uint32_t id = it->first;
        const bool live = std::any_of(items.begin(), items.end(), [id](const ShelfItem& s) { return s.id == id; });
        it = live ? std::next(it) : icons_.erase(it);
    }
}

void Renderer::DrawDock(float w, float h, float a, const DockScene& d) {
    using namespace layout;
    const size_t n = d.items ? d.items->size() : 0;
    const size_t nclips = d.clips ? d.clips->size() : 0;
    const size_t selCount = d.selected ? d.selected->size() : 0;
    const DeckRegions R = Deck(w, d.view);
    const bool clipVisible = d.view < 1.99f, shelfVisible = d.view > 0.01f;
    const int fit = TilesFit(R.sx0, R.sx1);

    auto pill = [&](const D2D1_RECT_F& r, float radius, float alpha) {
        brush_->SetColor(White(alpha * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush_.Get());
    };
    auto iconButton = [&](const D2D1_RECT_F& r, IconKind k, bool enabled, bool hover, bool accent) {
        pill(r, 8.f, accent ? 0.22f : (hover && enabled ? 0.16f : 0.07f));
        DrawIcon(k, (r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, 14.f, White((enabled ? 0.9f : 0.3f) * a));
    };

    // ---- header: a label per half, icon buttons on the right (Snip is shared)
    wchar_t shelfLabel[28];
    if (selCount) swprintf_s(shelfLabel, L"%zu selected", selCount);
    else if (d.selectMode) wcscpy_s(shelfLabel, L"Select files");
    else if (n) swprintf_s(shelfLabel, L"Shelf \u00B7 %zu", n);
    else wcscpy_s(shelfLabel, L"Shelf");
    const float wb = w - 26.f * d.chipShift;  // make room for the notification chip
    const float btnLeft = (n > 0 ? SelectBtn(wb) : ZipBtn(wb)).left - 6.f;
    const bool pauseShown = clipVisible && PauseVisible(R);
    iconButton(ClipIconBtn(), IconKind::Clipboard, true, d.hoverBtn == DockBtn::Clip, d.panel);  // top-left: the clipboard
    if (clipVisible)
        Text(L"Clipboard", 9, fHdr_.Get(), D2D1::RectF(kHdrX, 10.f, std::max(kHdrX, std::min(pauseShown ? kHdrX + 72.f : R.cx1, btnLeft)), 32.f),
             White(0.9f * a * Clamp01((R.cx1 - R.cx0) / 70.f)));
    if (pauseShown) iconButton(PauseBtn(kHdrX), d.clipPaused ? IconKind::Play : IconKind::Pause, true, d.hoverBtn == DockBtn::Pause, d.clipPaused);
    if (shelfVisible)
        Text(shelfLabel, (UINT32)wcslen(shelfLabel), fHdr_.Get(), D2D1::RectF(kHdrX, 10.f, std::max(kHdrX, std::min(R.sx1, btnLeft)), 32.f),
             White(0.9f * a * Clamp01((R.sx1 - R.sx0) / 70.f)));
    if (!d.panel) {  // shelf buttons; the panel only keeps Clear (for the clipboard)
        if (n > 0) iconButton(SelectBtn(wb), IconKind::Select, d.view > 0.5f, d.hoverBtn == DockBtn::Select, d.selectMode);
        iconButton(ZipBtn(wb), IconKind::Zip, d.zippable && !d.zipBusy && d.view > 0.5f, d.hoverBtn == DockBtn::Zip, d.zipBusy);
        iconButton(SnipBtn(wb), IconKind::Scissors, true, d.hoverBtn == DockBtn::Snip, d.snipArmed);
    }
    iconButton(ClearBtn(wb), IconKind::Clear, d.view < 0.5f ? d.clips && std::any_of(d.clips->begin(), d.clips->end(), [](const ClipEntry& c) { return !c.pinned; }) : n > 0, d.hoverBtn == DockBtn::Clear, false);

    if (clipVisible && shelfVisible && R.split > 8.f && R.split < w - 8.f) {  // divider between the halves
        brush_->SetColor(White(0.10f * a));
        dc_->FillRectangle(D2D1::RectF(R.split - 0.5f, 40.f, R.split + 0.5f, 122.f), brush_.Get());
    }

    // ---- clipboard half
    if (clipVisible) {
        const float cx0 = R.cx0, cx1 = R.cx1;
        dc_->PushAxisAlignedClip(D2D1::RectF(0.f, 36.f, std::max(0.f, R.split - 4.f), kClipBottom + 1.f), D2D1_ANTIALIAS_MODE_ALIASED);
        if (nclips == 0) {
            Text(d.clipPaused ? L"Recording is paused" : L"Copied text and images appear here", d.clipPaused ? 19u : 34u, fSmall_.Get(),
                 D2D1::RectF(cx0, 44.f, cx1, 120.f), White(0.5f * a));
        } else for (size_t i = 0; i < nclips; ++i) {
            const ClipEntry& e = (*d.clips)[i];
            const D2D1_RECT_F r = ClipRowIn(cx0, cx1, *d.clips, i, d.clipScroll);
            if (r.bottom < 36.f) continue;
            if (r.top > kClipBottom) break;
            const bool flash = (int)i == d.flashClip;
            const bool hov = (int)i == d.hoverClip;
            pill(r, 7.f, flash ? 0.26f : (hov ? 0.12f : (e.pinned ? 0.085f : 0.055f)));
            // the pin: always on a pinned row, on hover for the others
            const D2D1_RECT_F pr = ClipPinIn(r);
            const float pinA = e.pinned ? (hov && d.hoverClipPin ? 1.f : 0.7f) : (hov ? (d.hoverClipPin ? 0.95f : 0.38f) : 0.f);
            const float textR = pinA > 0.f || e.pinned ? pr.left - 2.f : r.right - 10.f;
            if (pinA > 0.f) DrawIcon(IconKind::Pin, (pr.left + pr.right) * 0.5f, (pr.top + pr.bottom) * 0.5f, 12.f, White(pinA * a), 1.f, 0.6f);
            if (!e.image) {
                std::wstring line = flash ? (d.flashPasted ? L"Pasted" : L"Copied") : e.text;
                if (line.size() > 140) line.resize(140);
                for (auto& ch : line)
                    if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
                Text(line.c_str(), (UINT32)line.size(), fRow_.Get(), D2D1::RectF(r.left + 10.f, r.top, textR, r.bottom), White((flash ? 0.98f : 0.88f) * a));
            } else {
                const D2D1_RECT_F box = D2D1::RectF(r.left + 5.f, r.top + 4.f, r.left + 61.f, r.bottom - 4.f);
                if (ID2D1Bitmap1* tb = ClipThumb(e)) {
                    const float sc = std::min((box.right - box.left) / (float)e.tw, (box.bottom - box.top) / (float)e.th);
                    const float dw = (float)e.tw * sc, dh = (float)e.th * sc;
                    const float mx = (box.left + box.right) * 0.5f, my = (box.top + box.bottom) * 0.5f;
                    const D2D1_RECT_F dst = D2D1::RectF(mx - dw * 0.5f, my - dh * 0.5f, mx + dw * 0.5f, my + dh * 0.5f);
                    dc_->DrawBitmap(tb, &dst, a, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr, nullptr);
                    brush_->SetColor(White(0.16f * a));
                    dc_->DrawRectangle(dst, brush_.Get(), 1.f);
                }
                wchar_t l1[24], l2[64];
                wcscpy_s(l1, flash ? (d.flashPasted ? L"Pasted" : L"Copied") : L"Image");
                const double mb = (double)e.bytes / (1024.0 * 1024.0);
                if (mb >= 1.0) swprintf_s(l2, L"%d\u00D7%d \u00B7 %.1f MB", e.w, e.h, mb);
                else swprintf_s(l2, L"%d\u00D7%d \u00B7 %.0f KB", e.w, e.h, (double)e.bytes / 1024.0);
                Text(l1, (UINT32)wcslen(l1), fRow_.Get(), D2D1::RectF(r.left + 70.f, r.top + 3.f, textR, r.top + 21.f), White((flash ? 0.98f : 0.88f) * a));
                Text(l2, (UINT32)wcslen(l2), fSmall_.Get(), D2D1::RectF(r.left + 70.f, r.top + 20.f, textR, r.top + 37.f), White(0.45f * a));
            }
        }
        {  // fading previews: rows melt into the pill where the list continues
            const float maxS = d.clips ? std::max(0.f, ClipContentH(*d.clips) - (kClipBottom - kClipTop)) : 0.f;
            if (maxS > 0.5f) {
                const float x1 = std::max(cx0, R.split - 4.f);
                EdgeFadeV(0.f, x1, kClipBottom - 20.f, kClipBottom + 1.f, true, Clamp01((maxS - d.clipScroll) / 16.f));
                EdgeFadeV(0.f, x1, 36.f, 56.f, false, Clamp01(d.clipScroll / 16.f));
            }
        }
        dc_->PopAxisAlignedClip();
        if (shelfVisible && R.split > 30.f)  // the clipboard cards melt away towards the split instead of being cut
            EdgeFade(std::max(cx0, R.split - 4.f - 26.f), R.split - 4.f, 36.f, 124.f, true, a);
        if (d.clips) PruneClipThumbs(*d.clips);
    }

    // ---- shelf half
    if (shelfVisible) {
        const float sx0 = R.sx0, sx1 = R.sx1;
        dc_->PushAxisAlignedClip(D2D1::RectF(std::min(w, R.split + 4.f), 34.f, w, h), D2D1_ANTIALIAS_MODE_ALIASED);
        if (n == 0) {
            // The drop zone: dashed border that marches while a file hovers, light that follows the cursor,
            // a tray whose arrow lifts, and a label that counts the files.
            const D2D1_RECT_F z = D2D1::RectF(sx0, 44.f, sx1, 120.f);
            const float hot = Clamp01(d.dragAnim);
            brush_->SetColor(White((0.025f + 0.02f * hot) * a));
            dc_->FillRoundedRectangle(D2D1::RoundedRect(z, 14.f, 14.f), brush_.Get());
            if (hot > 0.01f && d.cursorX >= 0.f && EnsureSpot()) {
                spotBrush_->SetCenter(D2D1::Point2F(std::clamp(d.cursorX, z.left, z.right), std::clamp(d.cursorY, z.top, z.bottom)));
                spotBrush_->SetOpacity(0.16f * a * hot);
                dc_->FillRoundedRectangle(D2D1::RoundedRect(z, 14.f, 14.f), spotBrush_.Get());
            }
            brush_->SetColor(White((0.20f + 0.40f * hot) * a));
            dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(z.left + 0.6f, z.top + 0.6f, z.right - 0.6f, z.bottom - 0.6f), 14.f, 14.f),
                                      brush_.Get(), 1.2f, DashStyle(hot > 0.01f ? d.timeSec : 0.f));
            const float zx = (sx0 + sx1) * 0.5f, zy = z.top + 28.f;
            DrawIcon(IconKind::TrayBox, zx, zy + 4.f, 26.f, White((0.6f + 0.35f * hot) * a));
            DrawIcon(IconKind::ArrowDown, zx, zy - 2.f - 3.f * hot, 26.f, White((0.6f + 0.35f * hot) * a));
            wchar_t lbl[40];
            if (hot > 0.5f) {
                if (d.dragCount > 1) swprintf_s(lbl, L"Drop %d files", d.dragCount);
                else if (d.dragCount == 1) wcscpy_s(lbl, L"Drop 1 file");
                else wcscpy_s(lbl, L"Drop files");
            } else {
                wcscpy_s(lbl, L"Drop your files here");
            }
            Text(lbl, (UINT32)wcslen(lbl), fLabel_.Get(), D2D1::RectF(z.left, z.top + 48.f, z.right, z.top + 70.f), White(0.9f * a));
        } else {
            const float frac = std::fmod(std::max(0.f, d.scrollPx), 79.f);
            const size_t first = (size_t)(std::max(0.f, d.scrollPx) / 79.f);
            dc_->PushAxisAlignedClip(D2D1::RectF(sx0 - 6.f, 34.f, sx1 + 6.f, 125.f), D2D1_ANTIALIAS_MODE_ALIASED);
            for (int slot = 0; slot <= fit; ++slot) {  // one extra slot: the tile sliding in at the edge
                const size_t idx = first + (size_t)slot;
                if (idx >= n) break;
                const ShelfItem& it = (*d.items)[idx];
                const D2D1_RECT_F t = TileIn(sx0 - frac, slot);
                const bool hover = (int)idx == d.hoverTile;
                const bool isSel = d.selected && d.selected->count(it.id) > 0;
                const float dim = (d.dragging && isSel) ? 0.45f : 1.f;
                float landScale = 1.f;  // a freshly dropped tile pops in with a small settle
                for (const auto& l : d.lands)
                    if (l.first == it.id) landScale = l.second;
                D2D1_MATRIX_3X2_F savedTf;
                dc_->GetTransform(&savedTf);
                if (landScale != 1.f)
                    dc_->SetTransform(D2D1::Matrix3x2F::Scale(landScale, landScale, D2D1::Point2F((t.left + t.right) * 0.5f, (t.top + t.bottom) * 0.5f)) * savedTf);
                pill(t, 9.f, (isSel ? 0.20f : (hover ? 0.11f : 0.055f)) * dim);
                if (isSel) {
                    brush_->SetColor(White(0.5f * a * dim));
                    dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.left + 0.5f, t.top + 0.5f, t.right - 0.5f, t.bottom - 0.5f), 9.f, 9.f),
                                              brush_.Get(), 1.f);
                }

                const float cx = (t.left + t.right) * 0.5f;
                if (ID2D1Bitmap1* ic = Icon(it)) {
                    D2D1_RECT_F dst = D2D1::RectF(cx - kIconDip * 0.5f, t.top + 8.f, cx + kIconDip * 0.5f, t.top + 8.f + kIconDip);
                    dc_->DrawBitmap(ic, &dst, a * dim, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr, nullptr);
                }
                if (d.dropLimit > 1 && it.drops > 0) {  // drops left: filled dot = still available, hollow = used
                    const int shown = std::min(d.dropLimit, 6);
                    for (int k = 0; k < shown; ++k) {
                        const D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(t.left + 8.f + 6.f * (float)k, t.top + 6.f), 2.f, 2.f);
                        const bool left = k >= it.drops;
                        brush_->SetColor(White((left ? 0.85f : 0.4f) * a * dim));
                        if (left) dc_->FillEllipse(e, brush_.Get());
                        else dc_->DrawEllipse(e, brush_.Get(), 1.f);
                    }
                }
                const std::wstring name = it.Name();
                Text(name.c_str(), (UINT32)name.size(), fTile_.Get(), D2D1::RectF(t.left + 3.f, t.top + 44.f, t.right - 3.f, t.top + 62.f),
                     White(0.92f * a * dim));
                const std::wstring sub = it.IsZip() ? L"ZIP \u00B7 " + FormatSize(it) : FormatSize(it);
                Text(sub.c_str(), (UINT32)sub.size(), fSmall_.Get(), D2D1::RectF(t.left + 3.f, t.top + 62.f, t.right - 3.f, t.top + 80.f),
                     White(0.45f * a * dim));

                if (d.selectMode) {  // checkbox in the corner where the remove button is
                    const D2D1_RECT_F c = TileCloseIn(sx0 - frac, slot);
                    const D2D1_POINT_2F cp = D2D1::Point2F((c.left + c.right) * 0.5f, (c.top + c.bottom) * 0.5f);
                    if (isSel) {
                        brush_->SetColor(White(0.92f * a * dim));
                        dc_->FillEllipse(D2D1::Ellipse(cp, 7.5f, 7.5f), brush_.Get());
                        brush_->SetColor(D2D1::ColorF(0.04f, 0.04f, 0.045f, a * dim));
                        dc_->DrawLine(D2D1::Point2F(cp.x - 3.2f, cp.y + 0.2f), D2D1::Point2F(cp.x - 0.8f, cp.y + 2.6f), brush_.Get(), 1.6f);
                        dc_->DrawLine(D2D1::Point2F(cp.x - 0.8f, cp.y + 2.6f), D2D1::Point2F(cp.x + 3.4f, cp.y - 2.4f), brush_.Get(), 1.6f);
                    } else {
                        brush_->SetColor(White(0.55f * a * dim));
                        dc_->DrawEllipse(D2D1::Ellipse(cp, 7.f, 7.f), brush_.Get(), 1.3f);
                    }
                } else if (hover) {
                    const D2D1_RECT_F c = TileCloseIn(sx0 - frac, slot);
                    const float ccx = (c.left + c.right) * 0.5f, ccy = (c.top + c.bottom) * 0.5f;
                    brush_->SetColor(White((d.hoverClose ? 0.34f : 0.18f) * a));
                    dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ccx, ccy), 8.f, 8.f), brush_.Get());
                    brush_->SetColor(White(0.9f * a));
                    dc_->DrawLine(D2D1::Point2F(ccx - 3.f, ccy - 3.f), D2D1::Point2F(ccx + 3.f, ccy + 3.f), brush_.Get(), 1.3f);
                    dc_->DrawLine(D2D1::Point2F(ccx - 3.f, ccy + 3.f), D2D1::Point2F(ccx + 3.f, ccy - 3.f), brush_.Get(), 1.3f);
                }
                dc_->SetTransform(savedTf);
            }
            {  // fading previews: tiles melt into the pill at the edges they scroll under
                const float contentW0 = (float)n * 79.f - 7.f, viewW0 = sx1 - sx0;
                const float maxS = contentW0 - viewW0;
                if (maxS > 0.5f) {
                    EdgeFade(sx1 - 24.f, sx1 + 6.f, 36.f, 124.f, true, Clamp01((maxS - d.scrollPx) / 20.f));
                    EdgeFade(sx0 - 6.f, sx0 + 22.f, 36.f, 124.f, false, Clamp01(d.scrollPx / 20.f));
                }
                if (clipVisible && R.split > 30.f)  // the shelf's edge facing the clipboard while the split opens or closes
                    EdgeFade(R.split + 4.f, R.split + 4.f + 26.f, 36.f, 124.f, false, 1.f);
            }
            dc_->PopAxisAlignedClip();
            if (d.marquee) {  // rubber-band selection rectangle
                const D2D1_RECT_F& m = d.marqueeRect;
                brush_->SetColor(White(0.09f * a));
                dc_->FillRectangle(m, brush_.Get());
                brush_->SetColor(White(0.42f * a));
                dc_->DrawRectangle(D2D1::RectF(m.left + 0.5f, m.top + 0.5f, m.right - 0.5f, m.bottom - 0.5f), brush_.Get(), 1.f);
            }
            const float contentW = (float)n * 79.f - 7.f, viewW = sx1 - sx0;
            if (contentW > viewW + 0.5f) {  // thin scroll indicator
                const float x0 = sx0, x1 = sx1, y = 125.f;
                brush_->SetColor(White(0.08f * a));
                dc_->FillRectangle(D2D1::RectF(x0, y, x1, y + 2.f), brush_.Get());
                const float thumbW = (x1 - x0) * viewW / contentW;
                const float tx = x0 + ((x1 - x0) - thumbW) * Clamp01(d.scrollPx / (contentW - viewW));
                brush_->SetColor(White(0.4f * a));
                dc_->FillRectangle(D2D1::RectF(tx, y, tx + thumbW, y + 2.f), brush_.Get());
            }
        }

        // ---- bottom bar: rename field / status / hint
        const D2D1_RECT_F bar = BottomBarIn(sx0, sx1);
        if (d.edit && d.editText) {
            pill(bar, 8.f, 0.09f);
            brush_->SetColor(White(0.28f * a));
            dc_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(bar.left + 0.5f, bar.top + 0.5f, bar.right - 0.5f, bar.bottom - 0.5f), 8.f, 8.f),
                                      brush_.Get(), 1.f);
            const float tx = bar.left + 10.f, maxW = (bar.right - 116.f) - tx;
            Ptr<IDWriteTextLayout> lay;
            const std::wstring& txt = *d.editText;
            if (SUCCEEDED(dw_->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), fRow_.Get(), 4000.f, bar.bottom - bar.top, &lay))) {
                lay->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                const DWRITE_TRIMMING noTrim{DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0};
                lay->SetTrimming(&noTrim, nullptr);
                DWRITE_TEXT_METRICS tm{};
                lay->GetMetrics(&tm);
                float caretX = 0.f, cy = 0.f;
                DWRITE_HIT_TEST_METRICS hm{};
                lay->HitTestTextPosition((UINT32)std::min<size_t>((size_t)d.editCaret, txt.size()), FALSE, &caretX, &cy, &hm);
                // keep the caret visible inside the field when the name is long
                const float scrollX = std::max(0.f, caretX + 4.f - maxW);
                dc_->PushAxisAlignedClip(D2D1::RectF(tx, bar.top, tx + maxW, bar.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
                if (d.editSelAll && !txt.empty()) {
                    brush_->SetColor(White(0.22f * a));
                    dc_->FillRectangle(D2D1::RectF(tx - scrollX, bar.top + 4.f, tx - scrollX + tm.widthIncludingTrailingWhitespace, bar.bottom - 4.f), brush_.Get());
                }
                brush_->SetColor(White(0.95f * a));
                dc_->DrawTextLayout(D2D1::Point2F(tx - scrollX, bar.top), lay.Get(), brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
                if (!d.editSelAll) {
                    brush_->SetColor(White(0.95f * a));
                    dc_->DrawLine(D2D1::Point2F(tx - scrollX + caretX, bar.top + 5.f), D2D1::Point2F(tx - scrollX + caretX, bar.bottom - 5.f), brush_.Get(), 1.2f);
                }
                dc_->PopAxisAlignedClip();
            }
            Text(L".zip", 4, fRow_.Get(), D2D1::RectF(bar.right - 114.f, bar.top, bar.right - 76.f, bar.bottom), White(0.5f * a));
            Text(L"Enter \u21B5  Esc", 12, fSmall_.Get(), D2D1::RectF(bar.right - 84.f, bar.top, bar.right - 4.f, bar.bottom), White(0.45f * a));
        } else {
            const wchar_t* msg = nullptr;
            if (d.zipBusy) msg = L"Creating zip\u2026";
            else if (d.snipArmed) msg = L"Waiting for your screenshot\u2026";
            wchar_t hint[96];
            if (!d.zipBusy && !d.snipArmed && d.selectMode && !selCount && n) {
                msg = L"Click files to select them";
            } else if (!d.zipBusy && !d.snipArmed && selCount) {
                if (sx1 - sx0 > 300.f) swprintf_s(hint, L"%zu selected \u00B7 drag them out together \u00B7 Zip packs only these", selCount);
                else swprintf_s(hint, L"%zu selected", selCount);
                msg = hint;
            } else if (!d.zipBusy && !d.snipArmed && n) {
                if (sx1 - sx0 > 300.f) msg = L"Hold and drag to select \u00B7 drag a tile out to share \u00B7 Zip packs all";
            }
            const bool isHowTo = msg && !d.zipBusy && !d.snipArmed && !selCount && !d.selectMode;
            if (msg) Text(msg, (UINT32)wcslen(msg), fSmall_.Get(), bar, White(0.42f * a * (isHowTo ? d.hintA : 1.f)));
        }
        if (d.items) PruneIcons(*d.items);
        dc_->PopAxisAlignedClip();
    }
}

}  // namespace mydock
