#include "NotchRender.h"

#include <d2d1_1helper.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>

namespace mydock {
using namespace layout;

namespace {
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
    fTitle_.Attach(MakeFormat(17.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fSmall_.Attach(MakeFormat(11.f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fRow_.Attach(MakeFormat(12.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_LEADING, true));
    fHdr_.Attach(MakeFormat(12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, false));
    fBtn_.Attach(MakeFormat(11.5f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, false));
    fTile_.Attach(MakeFormat(11.f, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_TEXT_ALIGNMENT_CENTER, true));
    if (!fLabel_ || !fTitle_ || !fSmall_ || !fRow_ || !fHdr_ || !fBtn_ || !fTile_) { Release(); return false; }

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
    noiseBrush_.Reset(); noise_.Reset(); glowBrush_.Reset(); brush_.Reset();
    icons_.clear();
    for (auto& g : iconGeo_) g.Reset();
    iconStroke_.Reset();
    fLabel_.Reset(); fTitle_.Reset(); fSmall_.Reset(); fRow_.Reset(); fHdr_.Reset(); fBtn_.Reset(); fTile_.Reset();
    ellipsis_.Reset(); dw_.Reset();
    effect_.Reset(); visual_.Reset(); target_.Reset(); dcomp_.Reset();
    dc_.Reset(); d2dDevice_.Reset(); d2dFactory_.Reset();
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
    dc_->BeginDraw();
    dc_->Clear(D2D1::ColorF(0, 0, 0, 0));
    Draw(s);
    HRESULT hr = dc_->EndDraw();
    dc_->SetTarget(nullptr);
    if (FAILED(hr)) { Release(); return false; }  // D2DERR_RECREATE_TARGET and friends

    hr = swap_->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) { Release(); return false; }
    return true;
}

void Renderer::Text(const wchar_t* t, UINT32 n, IDWriteTextFormat* f, const D2D1_RECT_F& r, D2D1_COLOR_F c) {
    brush_->SetColor(c);
    dc_->DrawText(t, n, f, r, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Renderer::Draw(const Scene& s) {
    const float h = std::max(s.pillH, 20.f);
    const float w = s.pillW;
    const float x0 = (kWinW - w) * 0.5f;
    const float r = std::min(15.f + 9.f * Clamp01(s.progress), h);

    // Pill: the rect starts above the window so the top corners are clipped -> flush with the
    // screen edge, only the bottom corners are rounded (notch look).
    D2D1_ROUNDED_RECT rr{D2D1::RectF(x0, -r, x0 + w, h), r, r};
    brush_->SetColor(D2D1::ColorF(0.039f, 0.039f, 0.043f, 1.f));  // matte black
    dc_->FillRoundedRectangle(rr, brush_.Get());

    if (noiseBrush_) {
        noiseBrush_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0));
        dc_->FillRoundedRectangle(rr, noiseBrush_.Get());
    }

    // Notification light: a soft warm glow from the top-right corner (where the bell sits). Filling the pill
    // itself with the gradient clips it to the pill shape for free.
    if (s.glow > 0.003f && EnsureGlow()) {
        const float gr = (44.f + 34.f * Clamp01(s.progress)) * (1.f + 0.08f * (float)std::min(std::max(s.unread - 1, 0), 4));
        glowBrush_->SetCenter(D2D1::Point2F(x0 + w - 16.f, 2.f));
        glowBrush_->SetRadiusX(gr);
        glowBrush_->SetRadiusY(gr);
        glowBrush_->SetOpacity(s.glow);
        dc_->FillRoundedRectangle(rr, glowBrush_.Get());
    }

    // 1px inner specular border (rgba 255,255,255,0.12), brighter while a file drag is over us.
    D2D1_ROUNDED_RECT inner{D2D1::RectF(x0 + 0.5f, -r, x0 + w - 0.5f, h - 0.5f), r - 0.5f, r - 0.5f};
    brush_->SetColor(White(s.dragHot ? 0.38f : 0.12f));
    dc_->DrawRoundedRectangle(inner, brush_.Get(), 1.f);

    // Content is laid out in pill-local coordinates.
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0));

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
    const bool showBell = s.unread > 0 || s.notifHist;  // expanded view: bright when unread, dim for older items
    const bool idleBell = s.unread > 0;                 // idle pill: only while something is unread

    // ---- idle label
    const float idleA = Clamp01(1.f - s.progress * 2.5f);
    if (idleA > 0.01f) {
        const bool hasTimer = s.timerText && !s.timerText->empty();
        const float pad = idleBell ? 16.f : 0.f;  // room for the bell on the right
        const float labelRight = hasTimer ? w - 62.f - pad : w;
        const float labelLeft = hasTimer ? 0.f : 0.f;
        Text(L"mydock", 6, fLabel_.Get(), D2D1::RectF(labelLeft, 0, labelRight, h), White(0.92f * idleA));
        if (hasTimer)
            Text(s.timerText->c_str(), (UINT32)s.timerText->size(), fBtn_.Get(),
                 D2D1::RectF(w - 66.f - pad, 0, w - 22.f - pad, h), White(0.8f * idleA));
        if (s.mic != MicState::None) {
            brush_->SetColor(s.mic == MicState::Active ? D2D1::ColorF(0.204f, 0.78f, 0.349f, idleA)
                                                       : D2D1::ColorF(1.f, 0.27f, 0.227f, idleA));
            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w - 14.f - pad, h * 0.5f), 3.5f, 3.5f), brush_.Get());
        }
        if (idleBell) {
            DrawIcon(IconKind::Bell, w - 17.f, h * 0.5f, 12.f, White(0.9f * idleA), 1.f, s.bellRot, 12.f, 3.f);
            if (s.dnd) ball(w - 11.f, h * 0.5f - 6.f, idleA);
        }
    }

    // ---- expanded content
    const float expA = Clamp01((s.progress - 0.45f) / 0.55f);
    if (expA > 0.01f) {
        if (showBell && !s.dockOverride) {  // bell, top right of every expanded slide
            const bool unread = s.unread > 0;
            DrawIcon(IconKind::Bell, w - 22.f, 20.f, 14.f, White((unread ? 0.92f : 0.45f) * expA), 1.f, s.bellRot, 12.f, 3.f);
            if (unread && s.dnd) ball(w - 16.f, 13.f, expA);
            if (s.unread > 1) {
                wchar_t n[8];
                swprintf_s(n, L"%d", s.unread > 99 ? 99 : s.unread);
                Text(n, (UINT32)wcslen(n), fSmall_.Get(), D2D1::RectF(w - 48.f, 11.f, w - 33.f, 29.f), White(0.65f * expA));
            }
        }
        if (s.dockOverride) {
            DrawDock(w, h, expA, s.dock);
        } else {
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
                    if (ids && i < (int)ids->size() && (*ids)[i] == L"dock") {
                        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0 + shift, 0));
                        DrawDock(w, h, a, s.dock);
                        dc_->SetTransform(D2D1::Matrix3x2F::Translation(x0, 0));
                        continue;
                    }
                    const float cx = w * 0.5f + shift;
                    const std::wstring& t = (*titles)[i];
                    Text(t.c_str(), (UINT32)t.size(), fTitle_.Get(),
                         D2D1::RectF(cx - w * 0.5f, h * 0.30f, cx + w * 0.5f, h * 0.30f + 30.f), White(0.95f * a));
                    wchar_t sub[32];
                    swprintf_s(sub, L"%d of %d", i + 1, count);
                    Text(sub, (UINT32)wcslen(sub), fSmall_.Get(),
                         D2D1::RectF(cx - w * 0.5f, h * 0.30f + 30.f, cx + w * 0.5f, h * 0.30f + 50.f), White(0.45f * a));
                }
                if (count > 1) {  // navigation icons (one per slide): dull grey when idle, lit white + soft glow when active
                    const float gap = 28.f, cy = h - 15.f;
                    const float iconSize = 15.f;  // same size for every icon, active or not
                    const float startX = w * 0.5f - gap * (count - 1) * 0.5f;
                    for (int i = 0; i < count; ++i) {
                        const float k = 1.f - std::min(1.f, std::fabs((float)i - s.slidePos));  // 1 = active, eases while sliding
                        const float cx = startX + i * gap;
                        const float lift = 1.5f * k;  // the active icon floats up a little
                        const std::wstring empty;
                        const std::wstring& id = (ids && i < (int)ids->size()) ? (*ids)[i] : empty;
                        const float grey = 0.40f + 0.60f * k;  // 0.40 = dull, 1.0 = white
                        const D2D1_COLOR_F col = D2D1::ColorF(grey, grey, grey, (0.55f + 0.45f * k) * expA);
                        IconKind kind;
                        if (IconForSlide(id, kind)) {
                            if (k > 0.02f) {  // glow from behind: the same icon redrawn with fatter, fainter strokes
                                DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.05f * k * expA), 6.0f);
                                DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.08f * k * expA), 4.0f);
                                DrawIcon(kind, cx, cy - lift, iconSize, D2D1::ColorF(1.f, 1.f, 1.f, 0.12f * k * expA), 2.7f);
                            }
                            DrawIcon(kind, cx, cy - lift, iconSize, col);
                        } else {  // unknown slide id: fall back to the old dot
                            brush_->SetColor(col);
                            dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.5f + k, 2.5f + k), brush_.Get());
                        }
                    }
                }
            }
        }
    }
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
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
    // Move the pivot (ox, oy) to the origin, rotate, scale, then put the icon's centre at (cx, cy).
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(-ox, -oy) * D2D1::Matrix3x2F::Rotation(rot * 57.29578f) *
                      D2D1::Matrix3x2F::Scale(sc, sc) *
                      D2D1::Matrix3x2F::Translation(cx + (ox - 12.f) * sc, cy + (oy - 12.f) * sc) * saved);
    brush_->SetColor(color);
    dc_->DrawGeometry(iconGeo_[ix].Get(), brush_.Get(), kIconStroke * strokeScale, iconStroke_.Get());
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
    (void)h;
    const size_t n = d.items ? d.items->size() : 0;
    const size_t nclips = d.clips ? d.clips->size() : 0;
    const size_t selCount = d.selected ? d.selected->size() : 0;

    auto pill = [&](const D2D1_RECT_F& r, float radius, float alpha) {
        brush_->SetColor(White(alpha * a));
        dc_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush_.Get());
    };
    auto tab = [&](const D2D1_RECT_F& r, const wchar_t* label, bool active, bool hover) {
        if (active) pill(r, 8.f, 0.12f);
        else if (hover) pill(r, 8.f, 0.06f);
        Text(label, (UINT32)wcslen(label), fBtn_.Get(), r, White((active ? 0.95f : 0.58f) * a));
    };
    auto button = [&](const D2D1_RECT_F& r, const wchar_t* label, bool enabled, bool hover, bool accent) {
        pill(r, 8.f, accent ? 0.22f : (hover && enabled ? 0.16f : 0.07f));
        Text(label, (UINT32)wcslen(label), fBtn_.Get(), r, White((enabled ? 0.92f : 0.32f) * a));
    };

    wchar_t filesLabel[24];
    if (selCount) swprintf_s(filesLabel, L"%zu selected", selCount);
    else if (n) swprintf_s(filesLabel, L"Files \u00B7 %zu", n);
    else wcscpy_s(filesLabel, L"Files");
    tab(TabFilesRect(), filesLabel, d.tab == 0, d.hoverBtn == DockBtn::TabFiles);
    tab(TabClipRect(), L"Clipboard", d.tab == 1, d.hoverBtn == DockBtn::TabClip);

    if (d.tab == 0) {
        wchar_t zipLabel[16];
        if (d.zipBusy) wcscpy_s(zipLabel, L"\u2026");
        else if (selCount) swprintf_s(zipLabel, L"Zip %zu", selCount);  // "Zip 3" = only the 3 selected
        else wcscpy_s(zipLabel, L"Zip");
        button(ZipBtn(w), zipLabel, d.zippable && !d.zipBusy, d.hoverBtn == DockBtn::Zip, d.zipBusy);
        button(SnipBtn(w), L"Snip", true, d.hoverBtn == DockBtn::Snip, d.snipArmed);
    }
    button(ClearBtn(w), L"Clear", d.tab == 0 ? n > 0 : nclips > 0, d.hoverBtn == DockBtn::Clear, false);

    // ---------------------------------------------------------------- Files tab
    if (d.tab == 0) {
        if (n == 0) {
            Text(L"Drop files here", 15, fSmall_.Get(), D2D1::RectF(16.f, 44.f, w - 16.f, 128.f), White(0.5f * a));
        } else {
            for (int slot = 0; slot < kTiles; ++slot) {
                const size_t idx = (size_t)(d.scroll + slot);
                if (idx >= n) break;
                const ShelfItem& it = (*d.items)[idx];
                const D2D1_RECT_F t = Tile(slot);
                const bool hover = (int)idx == d.hoverTile;
                const bool isSel = d.selected && d.selected->count(it.id) > 0;
                const float dim = (d.dragging && isSel) ? 0.45f : 1.f;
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

                if (hover) {
                    const D2D1_RECT_F c = TileClose(slot);
                    const float ccx = (c.left + c.right) * 0.5f, ccy = (c.top + c.bottom) * 0.5f;
                    brush_->SetColor(White((d.hoverClose ? 0.34f : 0.18f) * a));
                    dc_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ccx, ccy), 8.f, 8.f), brush_.Get());
                    brush_->SetColor(White(0.9f * a));
                    dc_->DrawLine(D2D1::Point2F(ccx - 3.f, ccy - 3.f), D2D1::Point2F(ccx + 3.f, ccy + 3.f), brush_.Get(), 1.3f);
                    dc_->DrawLine(D2D1::Point2F(ccx - 3.f, ccy + 3.f), D2D1::Point2F(ccx + 3.f, ccy - 3.f), brush_.Get(), 1.3f);
                }
            }
            if (d.marquee) {  // rubber-band selection rectangle
                const D2D1_RECT_F& m = d.marqueeRect;
                brush_->SetColor(White(0.09f * a));
                dc_->FillRectangle(m, brush_.Get());
                brush_->SetColor(White(0.42f * a));
                dc_->DrawRectangle(D2D1::RectF(m.left + 0.5f, m.top + 0.5f, m.right - 0.5f, m.bottom - 0.5f), brush_.Get(), 1.f);
            }
            if (n > (size_t)kTiles) {  // thin scroll indicator
                const float x0 = 16.f, x1 = w - 16.f, y = 130.f;
                brush_->SetColor(White(0.08f * a));
                dc_->FillRectangle(D2D1::RectF(x0, y, x1, y + 2.f), brush_.Get());
                const float span = (float)(n - kTiles);
                const float thumbW = (x1 - x0) * (float)kTiles / (float)n;
                const float tx = x0 + ((x1 - x0) - thumbW) * (span > 0 ? (float)d.scroll / span : 0.f);
                brush_->SetColor(White(0.4f * a));
                dc_->FillRectangle(D2D1::RectF(tx, y, tx + thumbW, y + 2.f), brush_.Get());
            }
        }

        // ---- bottom bar: rename field / status / hint
        const D2D1_RECT_F bar = BottomBar(w);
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
            if (!d.zipBusy && !d.snipArmed && selCount) {
                swprintf_s(hint, L"%zu selected \u00B7 drag them out together \u00B7 Zip packs only these", selCount);
                msg = hint;
            } else if (!d.zipBusy && !d.snipArmed && n) {
                msg = L"Hold and drag to select \u00B7 drag a tile out to share \u00B7 Zip packs all";
            }
            if (msg) Text(msg, (UINT32)wcslen(msg), fSmall_.Get(), bar, White(0.42f * a));
        }
        if (d.items) PruneIcons(*d.items);
        return;
    }

    // ---------------------------------------------------------------- Clipboard tab
    if (nclips == 0) {
        Text(L"Copied text appears here", 24, fSmall_.Get(), D2D1::RectF(16.f, 44.f, w - 16.f, 128.f), White(0.5f * a));
        return;
    }
    for (size_t i = 0; i < nclips && i < FileShelf::kClipSlots; ++i) {
        const D2D1_RECT_F r = ClipRow(w, (int)i);
        const bool flash = (int)i == d.flashClip;
        pill(r, 7.f, flash ? 0.26f : ((int)i == d.hoverClip ? 0.12f : 0.055f));
        std::wstring line = (*d.clips)[i];
        if (line.size() > 140) line.resize(140);
        for (auto& ch : line)
            if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        if (flash) line = L"Copied";
        Text(line.c_str(), (UINT32)line.size(), fRow_.Get(), D2D1::RectF(r.left + 10.f, r.top, r.right - 10.f, r.bottom), White((flash ? 0.98f : 0.88f) * a));
    }
}

}  // namespace mydock
