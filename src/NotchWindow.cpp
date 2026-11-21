#include "NotchWindow.h"

#include "AppLaunch.h"

#include <dwmapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "Util.h"

namespace mydock {
using namespace layout;

namespace {
constexpr wchar_t kClass[] = L"MyDockNotchWindow";
constexpr UINT_PTR IDT_ANIM = 1;  // unused since the frame pump; kept so old message routes still compile
constexpr UINT WM_FRAME = WM_APP + 1;
constexpr float kSwipeMin = 100.f;      // wheel units of travel before a touchpad swipe counts
constexpr float kStickySplit = 1.8f;   // leaving the Split takes this many times the normal swipe travel
constexpr float kStepCooldown = 0.08f; // seconds after a step before the next swipe counts
constexpr float kPreviewSec = 3.0f;    // how long the idle notification preview stays
constexpr float kChipSec = 3.0f;       // how long the logo chip stays beside the bell (longer while hovered)
constexpr UINT_PTR IDT_CHIP = 6;
constexpr float kBannerExt = 34.f;     // DIPs the idle pill grows on each side for a notification preview
constexpr UINT_PTR IDT_HINT = 5;
constexpr float kPadPx = 0.66f;        // DIPs of shelf scroll per wheel unit (79 DIP tile per 120)
constexpr UINT_PTR IDT_HOVER_IN = 2;
constexpr UINT_PTR IDT_HOVER_OUT = 3;
constexpr UINT_PTR IDT_FLASH = 4;
constexpr UINT kCollapseDebounceMs = 300;
constexpr float kPullMax = 40.f;        // rubber-band asymptote (DIP)
constexpr float kPullTrigger = 16.f;    // pull distance that opens the dock on release

float Rubber(float dy) { return kPullMax * (1.f - std::exp(-dy / kPullMax)); }

std::wstring TitleFor(const std::wstring& id) {
    if (id == L"music") return L"Now Playing";
    if (id == L"clipboard") return L"Clipboard & Shelf";
    if (id == L"controls") return L"Control Center";
    if (id == L"launcher") return L"Quick Launcher";
    if (id == L"clock") return L"Clock & Timer";
    return id;
}

}  // namespace

// ------------------------------------------------------------------ Spring
bool Spring::Step(float dt) {
    if (Settled()) return false;
    const float c = 2.f * z * std::sqrt(k);
    const int n = std::max(1, (int)std::ceil(dt / (1.f / 240.f)));
    const float h = dt / (float)n;
    for (int i = 0; i < n; ++i) {
        v += (-k * (x - t) - c * v) * h;
        x += v * h;
    }
    if (std::fabs(x - t) < 0.05f && std::fabs(v) < 0.5f) {
        Snap();
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ lifecycle
bool NotchWindow::Create(HINSTANCE hi, const Config& cfg) {
    hi_ = hi;
    cfg_ = cfg;
    RebuildSlides();
    ResolveMonitor();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DBLCLKS;  // double-click a zip tile to rename it
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    hwnd_ = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            kClass, L"mydock", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, hi, this);
    if (!hwnd_) return false;

    sw_.k = sh_.k = 420.f;
    sw_.z = sh_.z = 0.78f;
    sop_.k = 260.f; sop_.z = 1.f;
    sslide_.k = 300.f; sslide_.z = 0.9f;
    sview_.k = 300.f; sview_.z = 0.9f;
    sext_.k = 420.f; sext_.z = 0.78f;
    sw_.x = sw_.t = IdleWidth();
    sh_.x = sh_.t = kIdleH;
    sop_.x = sop_.t = 1.f;

    shelf_.Init(hwnd_, [this](bool added) { OnShelfChanged(added); });
    Reposition();
    RegisterDropWindow(hwnd_, this);
    strip_.Create(hi, this, [this](StripEvent e) { OnStripEvent(e); });
    strip_.Place(monRc_, dpi_, cfg_.offsetX);

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    RenderNow();
    return true;
}

void NotchWindow::Destroy() {
    if (!hwnd_) return;
    StopPump();
    KillTimer(hwnd_, IDT_ANIM);
    KillTimer(hwnd_, IDT_HOVER_IN);
    KillTimer(hwnd_, IDT_HOVER_OUT);
    if (editMode_) EndEdit(false);
    shelf_.Shutdown();  // deletes temp zips / snips
    strip_.Destroy();
    RevokeDropWindow(hwnd_);
    rend_.Release();
    HWND h = hwnd_;
    hwnd_ = nullptr;
    DestroyWindow(h);
}

void NotchWindow::ApplyConfig(const Config& cfg) {
    cfg_ = cfg;
    RebuildSlides();
    if (!hwnd_) return;
    Reposition();
    if (!cfg_.expandOnHover && hoverArmed_) {
        KillTimer(hwnd_, IDT_HOVER_IN);
        hoverArmed_ = false;
    }
    UpdateClickThrough();
    UpdateStrip();
    Retarget();
}

void NotchWindow::RebuildSlides() {
    // The clipboard slide (clipboard + file shelf) is always present: it is where staged files live.
    slideIds_.clear();
    for (auto& id : cfg_.EnabledSlides())
        if (id != L"dock") slideIds_.push_back(id);
    if (std::find(slideIds_.begin(), slideIds_.end(), L"clipboard") == slideIds_.end()) slideIds_.insert(slideIds_.begin(), L"clipboard");
    slideTitles_.clear();
    for (auto& id : slideIds_) slideTitles_.push_back(TitleFor(id));
    const int n = (int)slideIds_.size();
    slideIndex_ = n ? std::clamp(slideIndex_, 0, n - 1) : 0;
}

void NotchWindow::SetMic(MicState m) {
    if (mic_ == m) return;
    mic_ = m;
    Invalidate();
}

void NotchWindow::SetTimerText(const std::wstring& t) {
    if (timerText_ == t) return;
    const bool widthChanged = timerText_.empty() != t.empty();
    timerText_ = t;
    if (widthChanged) Retarget();
    else Invalidate();
}

// ------------------------------------------------------------------ placement
float NotchWindow::IdleWidth() const { return kIdleW + (timerText_.empty() ? 0.f : 50.f) + (shelf_.Empty() ? 0.f : 16.f); }  // a little wider with staged files so the tray badge has room

void NotchWindow::ResolveMonitor() {
    struct Ctx { std::vector<HMONITOR> mons; HMONITOR primary; } ctx;
    ctx.primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    ctx.mons.push_back(ctx.primary);
    EnumDisplayMonitors(nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(p);
            if (m != c->primary) c->mons.push_back(m);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));

    const int idx = std::clamp(cfg_.monitorIndex, 0, (int)ctx.mons.size() - 1);
    HMONITOR mon = ctx.mons[idx];
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    monRc_ = mi.rcMonitor;

    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) || !dx) dx = 96;
    dpi_ = (int)dx;
}

void NotchWindow::Reposition() {
    if (!hwnd_) return;
    ResolveMonitor();
    const float s = dpi_ / 96.f;
    const int pxW = (int)std::lround(kWinW * s);
    const int pxH = (int)std::lround(kWinH * s);
    const int monW = monRc_.right - monRc_.left;
    const int x = monRc_.left + (monW - pxW) / 2 + (int)std::lround(cfg_.offsetX * s);

    shelf_.SetIconPx((int)std::lround(kIconDip * s));  // crisp icons at this DPI
    rgn_ = RECT{-1, -1, -1, -1};  // force the pill-shaped window region to be re-applied
    if (dpi_ != appliedDpi_) {  // swap-chain size is tied to DPI: rebuild lazily on next frame
        appliedDpi_ = dpi_;
        rend_.Release();
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, x, monRc_.top, pxW, pxH, SWP_NOACTIVATE);
    strip_.Place(monRc_, dpi_, cfg_.offsetX);
    Invalidate();
}

bool NotchWindow::PointInPill(POINT p) const {
    const float s = dpi_ / 96.f;
    const float winW = std::lround(kWinW * s);
    const float w = sw_.x * s, h = sh_.x * s;
    const float left = (winW - w) * 0.5f;
    return p.x >= left && p.x < left + w && p.y >= 0 && p.y < h;
}

bool NotchWindow::CursorOverPill() const {
    POINT p;
    if (!hwnd_ || !GetCursorPos(&p)) return false;
    ScreenToClient(hwnd_, &p);
    return PointInPill(p);
}

// ------------------------------------------------------------------ state machine
void NotchWindow::Expand() {
    if (dormant_ || expanded_) return;
    if (BannerAlpha() > 0.05f) {  // the preview's logo carries on into the open notch as a chip beside the bell
        chipA_ = BannerAlpha();
        chipT0_ = NowSec();
        SetTimer(hwnd_, IDT_CHIP, (UINT)(kChipSec * 1000) + 60, nullptr);
    }
    expanded_ = true;
    KillTimer(hwnd_, IDT_HOVER_OUT);
    KillTimer(hwnd_, IDT_HOVER_IN);
    hoverArmed_ = false;
    // Opens on Music (the first non-clipboard slide). Freshly staged files, or a file being dragged in,
    // open the clipboard slide on the full-width shelf instead, until the user swipes out of it.
    const int clip = ClipSlide();
    if (clip >= 0 && (dragActive_ || (shelfPriority_ && !shelf_.Empty()))) {
        slideIndex_ = clip;
        view_ = 2;
    } else {
        slideIndex_ = HomeSlide();
        view_ = shelf_.Empty() ? 0 : 1;  // coming back to the clipboard later shows the split
    }
    sslide_.x = sslide_.t = (float)slideIndex_;
    sview_.x = sview_.t = (float)view_;
    wheelAccum_ = 0;
    UpdateClickThrough();
    Retarget();
}

void NotchWindow::Collapse() {
    if (!expanded_) return;
    CloseNotifList();
    expanded_ = false;
    pull_ = 0.f;
    ClearHover();
    KillTimer(hwnd_, IDT_HOVER_OUT);
    UpdateClickThrough();
    Retarget();
}

void NotchWindow::ArmCollapse() {
    if (hwnd_) SetTimer(hwnd_, IDT_HOVER_OUT, kCollapseDebounceMs, nullptr);
}

float NotchWindow::TargetOpacity() const {
    if (dormant_) return 0.f;
    const bool active = expanded_ || dragActive_ || pressing_;
    switch (guard_.mode) {
        case ContextMode::BrowserClickThrough: return active ? 1.f : 0.35f;
        case ContextMode::FullscreenVideo:     return active ? 1.f : 0.f;
        default:                               return 1.f;
    }
}

void NotchWindow::Retarget() {
    const float ext = (!expanded_ && bannerWide_) ? 2.f * kBannerExt : 0.f;
    float tw = expanded_ ? kExpW : IdleWidth() + ext;
    float th = expanded_ ? kExpH : kIdleH;
    sext_.t = ext;
    if (!expanded_ && pull_ > 0.f) {
        th += pull_;
        tw += pull_ * 0.6f;
    }
    sw_.t = tw;
    sh_.t = th;
    sop_.t = TargetOpacity();
    sslide_.t = (float)slideIndex_;
    sview_.t = (float)view_;
    StartAnim();
}

void NotchWindow::UpdateClickThrough() {
    if (!hwnd_) return;
    const bool modeWantsIt = guard_.mode == ContextMode::BrowserClickThrough ||
                             guard_.mode == ContextMode::FullscreenVideo;
    const bool want = !dormant_ && modeWantsIt && !expanded_ && !dragActive_ && !pressing_;
    if (want == clickThrough_) return;
    clickThrough_ = want;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    ex = want ? (ex | WS_EX_TRANSPARENT) : (ex & ~(LONG_PTR)WS_EX_TRANSPARENT);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    if (want && hoverArmed_) {
        KillTimer(hwnd_, IDT_HOVER_IN);
        hoverArmed_ = false;
    }
}

void NotchWindow::UpdateStrip() {
    const bool want = !dormant_ && (guard_.mode == ContextMode::BrowserClickThrough ||
                                    guard_.mode == ContextMode::FullscreenVideo);
    strip_.Show(want);
    if (want) strip_.Raise();
}

void NotchWindow::ApplyGuard(const GuardState& gs) {
    guard_ = gs;
    if (!hwnd_) return;
    const bool nowDormant = gs.mode == ContextMode::Dormant;
    if (nowDormant && !dormant_) EnterDormant();
    else if (!nowDormant && dormant_) ExitDormant();

    if (!dormant_) {
        // Re-assert z-order: the strip must sit above the pill so it can catch drags while the
        // pill is click-through.
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    UpdateClickThrough();
    UpdateStrip();
    Retarget();
}

void NotchWindow::EnterDormant() {
    if (editMode_) EndEdit(false);
    dormant_ = true;
    pumpRun_ = false;
    KillTimer(hwnd_, IDT_ANIM);
    KillTimer(hwnd_, IDT_HOVER_IN);
    KillTimer(hwnd_, IDT_HOVER_OUT);
    animating_ = false;
    hoverArmed_ = false;
    expanded_ = dragActive_ = pressing_ = false;
    if (GetCapture() == hwnd_) ReleaseCapture();
    pull_ = 0.f;
    ClearHover();
    pressTile_ = -1;
    marquee_ = false;
    sw_.x = sw_.t = IdleWidth();
    sh_.x = sh_.t = kIdleH;
    sop_.x = sop_.t = 0.f;
    sslide_.x = sslide_.t = 0.f;
    sview_.x = sview_.t = 0.f;
    sext_.x = sext_.t = 0.f;
    bannerWide_ = false;
    view_ = 0;
    ShowWindow(hwnd_, SW_HIDE);
    strip_.Show(false);   // no 1px hit target: in-game mouse flicks can never trigger mydock
    rend_.Release();      // drop the D3D/D2D/DComp objects entirely while dormant
    TrimWorkingSet();
}

void NotchWindow::ExitDormant() {
    dormant_ = false;
    Reposition();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

void NotchWindow::OnStripEvent(StripEvent e) {
    if (dormant_) return;
    switch (e) {
        case StripEvent::Hover:
            // The strip stands in for the pill whenever the pill is click-through (browser or fullscreen video)
            if (guard_.mode != ContextMode::FullscreenVideo && guard_.mode != ContextMode::BrowserClickThrough) return;
            if (expanded_) { KillTimer(hwnd_, IDT_HOVER_OUT); return; }
            if (cfg_.expandOnHover && (!hoverArmed_ || NowSec() - hoverArmT_ > 1.5f)) {
                hoverArmed_ = true;
                hoverArmT_ = NowSec();
                SetTimer(hwnd_, IDT_HOVER_IN, (UINT)cfg_.hoverDelayMs, nullptr);
            }
            break;
        case StripEvent::Leave:
            if (hoverArmed_) {
                KillTimer(hwnd_, IDT_HOVER_IN);
                hoverArmed_ = false;
            }
            if (expanded_ && !dragActive_ && !CursorOverPill()) ArmCollapse();
            break;
        case StripEvent::Click:
            if ((guard_.mode == ContextMode::FullscreenVideo || guard_.mode == ContextMode::BrowserClickThrough) && !expanded_) Expand();
            break;
    }
}

// ------------------------------------------------------------------ drag & drop (in)
bool NotchWindow::AcceptsDrop() const { return !dormant_ && !draggingOut_; }

void NotchWindow::OnDragFiles(int count) { dragCount_ = count; }

void NotchWindow::OnDragMove(POINT screen) {
    if (!hwnd_) return;
    ScreenToClient(hwnd_, &screen);
    float xl = 0.f, yl = 0.f;
    if (ToPillLocal(screen.x, screen.y, xl, yl)) { dragCx_ = xl; dragCy_ = yl; }
}

void NotchWindow::OnDragEnter() {
    if (!AcceptsDrop()) return;
    dragFromSlide_ = expanded_ && !OnClipSlide() ? slideIndex_ : -1;
    dragActive_ = true;  // the notch shows the drop box (clipboard slide, shelf view) while the file hovers
    KillTimer(hwnd_, IDT_HOVER_OUT);
    UpdateClickThrough();
    if (!expanded_) Expand();
    else if (ClipSlide() >= 0) GoTo(ClipSlide(), 2);
    else Retarget();
    StartAnim();  // keeps frames coming while the file hovers (marching dashes, cursor light)
    Invalidate();
}

void NotchWindow::OnDragLeave() {
    if (!dragActive_) return;
    dragActive_ = false;
    dragCount_ = 0;
    dragCx_ = dragCy_ = -1.f;
    UpdateClickThrough();
    if (expanded_ && shelf_.Empty() && ClipSlide() >= 0)  // nothing was dropped: go back to where we were
        GoTo(dragFromSlide_ >= 0 ? dragFromSlide_ : ClipSlide(), 0);
    dragFromSlide_ = -1;
    if (expanded_ && !CursorOverPill()) ArmCollapse();  // a following DragEnter (strip -> pill) cancels it
    Retarget();
    Invalidate();
}

void NotchWindow::OnDrop(std::vector<std::wstring>&& paths) {
    dragActive_ = false;
    const size_t oldCount = shelf_.Items().size();
    shelf_.Add(std::move(paths));
    {   // a ripple from the drop point, and a small landing bounce for each new tile
        DropRipple r{dragCx_ >= 0.f ? dragCx_ : sw_.x * 0.5f, dragCy_ >= 0.f ? dragCy_ : 80.f, {}};
        QueryPerformanceCounter(&r.t0);
        ripples_.push_back(r);
        const auto& items = shelf_.Items();
        for (size_t i = oldCount; i < items.size(); ++i) {
            TileLand l{items[i].id, {}};
            l.sp.x = 55.f; l.sp.t = 100.f; l.sp.k = 200.f; l.sp.z = 0.566f;  // k 200, c 16 from the Motion Lab
            lands_.push_back(l);
        }
        dragCount_ = 0;
        dragCx_ = dragCy_ = -1.f;
    }
    dragFromSlide_ = -1;
    ShowHint();
    shelfPriority_ = !shelf_.Empty();
    shelfPosT_ = ShelfMaxPx(2);  // the shelf opens full width, showing the newest files
    UpdateClickThrough();
    if (!expanded_) Expand();
    else if (ClipSlide() >= 0) GoTo(ClipSlide(), shelf_.Empty() ? 0 : 2);
    if (!CursorOverPill()) ArmCollapse();
    Retarget();
    Invalidate();
}

// ------------------------------------------------------------------ input
int NotchWindow::ClipSlide() const {
    for (size_t i = 0; i < slideIds_.size(); ++i)
        if (slideIds_[i] == L"clipboard") return (int)i;
    return -1;
}

int NotchWindow::HomeSlide() const {
    for (size_t i = 0; i < slideIds_.size(); ++i)
        if (slideIds_[i] != L"clipboard") return (int)i;
    return 0;
}

float NotchWindow::ShelfMaxPx(int view) const {
    const DeckRegions r = Deck(kExpW, (float)view);
    const float contentW = (float)shelf_.Items().size() * 79.f - 7.f;
    return std::max(0.f, contentW - (r.sx1 - r.sx0));
}

bool NotchWindow::StepScroll(float dt) {
    if (scrollSnapPending_ && NowSec() - scrollInputT_ > 0.14f) {  // the glide ended: ease onto the nearest tile edge
        scrollSnapPending_ = false;
        shelfPosT_ = std::clamp(std::round(shelfPosT_ / 79.f) * 79.f, 0.f, ShelfMaxPx(view_));
    }
    if (shelfPos_ != shelfPosT_) {
        shelfPos_ += (shelfPosT_ - shelfPos_) * (1.f - std::exp(-dt / 0.05f));
        if (std::fabs(shelfPosT_ - shelfPos_) < 0.3f) shelfPos_ = shelfPosT_;
    }
    return shelfPos_ != shelfPosT_ || scrollSnapPending_;
}

int NotchWindow::TilesVisible() const {
    const DeckRegions r = Deck(kExpW, (float)view_);
    return TilesFit(r.sx0, r.sx1);
}

void NotchWindow::GoTo(int slide, int view) {
    const int n = (int)slideIds_.size();
    if (n == 0) return;
    if (view >= 1 && view_ < 1) ShowHint();
    // leaving the shelf (to Split, or to another slide) hands the notch back to Music on its next opening
    if ((view_ == 2 && view < 2) || (slideIndex_ == ClipSlide() && slide != slideIndex_)) shelfPriority_ = false;
    slideIndex_ = std::clamp(slide, 0, n - 1);
    view_ = std::clamp(view, 0, 2);
    wheelAccum_ = 0;
    ClearHover();
    ClampScroll();
    Retarget();
}

void NotchWindow::Navigate(int step) {
    if (!step) return;
    const int clip = ClipSlide(), n = (int)slideIds_.size();
    const int dir = step > 0 ? 1 : -1;
    const bool files = !shelf_.Empty() || dragActive_;
    if (OnClipSlide()) {
        if (dir > 0) {
            if (files) {
                if (view_ < 2) GoTo(slideIndex_, view_ + 1);  // Clipboard -> Split -> Shelf
                else if (slideIndex_ < n - 1) GoTo(slideIndex_ + 1, 0);  // out of the Shelf: needs the heavy swipe (see OnWheel)
            } else if (slideIndex_ < n - 1) {
                GoTo(slideIndex_ + 1, view_);
            }
        } else if (view_ > 0) {
            GoTo(slideIndex_, view_ - 1);
        }
    } else if (dir < 0 && clip >= 0 && slideIndex_ - 1 == clip) {
        GoTo(clip, files ? 1 : 0);  // back to the clipboard: files show the split
    } else {
        GoTo(slideIndex_ + dir, view_);
    }
}

bool NotchWindow::InputDockReady() const {
    if (!expanded_ || !OnClipSlide() || notifOpen_ || notifOpenAnim_ > 0.02f) return false;
    const float progress = (sw_.x - IdleWidth()) / (kExpW - IdleWidth());
    if (progress < 0.9f) return false;
    return std::fabs(sslide_.x - (float)slideIndex_) < 0.05f && std::fabs(sview_.x - (float)view_) < 0.02f;
}

void NotchWindow::OnMouseMove(int x, int y, WPARAM keys) {
    if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&t);
        tracking_ = true;
    }
    KillTimer(hwnd_, IDT_HOVER_OUT);  // cursor is back on the pill: cancel the collapse debounce
    const float s = dpi_ / 96.f;

    if (marquee_) {
        if (!(keys & MK_LBUTTON)) {
            marquee_ = false;
            if (GetCapture() == hwnd_) ReleaseCapture();
            Invalidate();
            return;
        }
        UpdateMarquee(x, y);
        return;
    }
    if (pressTile_ >= 0) {  // a staged tile is held: becomes a drag-out once the cursor moves far enough
        if (!(keys & MK_LBUTTON)) {
            pressTile_ = -1;
            if (GetCapture() == hwnd_) ReleaseCapture();
            return;
        }
        const int thr = std::max(4, GetSystemMetrics(SM_CXDRAG));
        const int dx = x - pressPt_.x, dy = y - pressPt_.y;
        if (dx * dx + dy * dy > thr * thr) StartDragOut(pressTile_);
        return;
    }
    if (pressing_) {
        const float dy = (y - pressY_) / s;
        if (dy > 4.f) pulled_ = true;
        pull_ = dy > 0.f ? Rubber(dy) : 0.f;
        Retarget();
        return;
    }
    if (!expanded_) {
        if (cfg_.expandOnHover && (!hoverArmed_ || NowSec() - hoverArmT_ > 1.5f)) {  // a stale flag can never block hover for good
            hoverArmed_ = true;
            hoverArmT_ = NowSec();
            SetTimer(hwnd_, IDT_HOVER_IN, (UINT)cfg_.hoverDelayMs, nullptr);
        }
    } else {
        UpdateHover(x, y);
    }
}

bool NotchWindow::ClearHover() {
    const bool changed = hoverBtn_ != DockBtn::None || hoverTile_ != -1 || hoverClose_ || hoverClip_ != -1;
    hoverBtn_ = DockBtn::None;
    hoverTile_ = -1;
    hoverClose_ = false;
    hoverClip_ = -1;
    return changed;
}

NotchWindow::DockHit NotchWindow::HitDock(int x, int y) const {
    DockHit h;
    if (!InputDockReady()) return h;
    const float w = sw_.x;
    const float wb = w - 26.f * (expanded_ ? chipA_ : 0.f);  // header buttons make room for the chip
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const DeckRegions R = Deck(w, sview_.x);

    if (Contains(ClearBtn(wb), xl, yl)) { h.btn = DockBtn::Clear; return h; }
    if (Contains(SnipBtn(wb), xl, yl)) { h.btn = DockBtn::Snip; return h; }
    if (Contains(ZipBtn(wb), xl, yl)) { h.btn = DockBtn::Zip; return h; }
    if (view_ >= 1 && xl >= R.split) {  // shelf half
        const auto& items = shelf_.Items();
        const int fit = TilesFit(R.sx0, R.sx1);
        const float frac = std::fmod(std::max(0.f, shelfPos_), 79.f);
        const int first = (int)(std::max(0.f, shelfPos_) / 79.f);
        if (xl >= R.sx0 && xl <= R.sx1) {
            for (int slot = 0; slot <= fit; ++slot) {
                const int idx = first + slot;
                if (idx >= (int)items.size()) break;
                if (Contains(TileCloseIn(R.sx0 - frac, slot), xl, yl)) { h.tile = idx; h.close = true; return h; }
                if (Contains(TileIn(R.sx0 - frac, slot), xl, yl)) { h.tile = idx; return h; }
            }
        }
        if (!items.empty() && Contains(D2D1_RECT_F{R.sx0, 40.f, R.sx1, 124.f}, xl, yl)) h.area = true;
    } else if (view_ <= 1 && xl < R.split) {  // clipboard half
        const int n = (int)std::min(shelf_.Clips().size(), FileShelf::kClipSlots);
        for (int i = 0; i < n; ++i)
            if (Contains(ClipRowIn(R.cx0, R.cx1, i), xl, yl)) { h.clip = i; return h; }
    }
    return h;
}

bool NotchWindow::ToPillLocal(int x, int y, float& xl, float& yl) const {
    const float s = dpi_ / 96.f;
    xl = x / s - (kWinW - sw_.x) * 0.5f;
    yl = y / s;
    return true;
}

std::vector<uint32_t> NotchWindow::SelectedIds() const {
    std::vector<uint32_t> ids;
    for (const ShelfItem& it : shelf_.Items())
        if (sel_.count(it.id)) ids.push_back(it.id);
    return ids;
}

void NotchWindow::PruneSelection() {
    for (auto it = sel_.begin(); it != sel_.end();) it = shelf_.IndexOfId(*it) < 0 ? sel_.erase(it) : std::next(it);
}

void NotchWindow::UpdateMarquee(int x, int y) {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const DeckRegions R = Deck(sw_.x, sview_.x);
    mqX1_ = std::clamp(xl, R.sx0, R.sx1);
    mqY1_ = std::clamp(yl, 40.f, 120.f);
    const float l = std::min(mqX0_, mqX1_), r = std::max(mqX0_, mqX1_);
    const float t = std::min(mqY0_, mqY1_), b = std::max(mqY0_, mqY1_);
    sel_ = mqBase_;
    const auto& items = shelf_.Items();
    const float frac = std::fmod(std::max(0.f, shelfPos_), 79.f);
    const int first = (int)(std::max(0.f, shelfPos_) / 79.f);
    for (int slot = 0; slot <= TilesFit(R.sx0, R.sx1); ++slot) {
        const int idx = first + slot;
        if (idx >= (int)items.size()) break;
        const D2D1_RECT_F tile = TileIn(R.sx0 - frac, slot);
        if (tile.left < r && tile.right > l && tile.top < b && tile.bottom > t) sel_.insert(items[(size_t)idx].id);
    }
    Invalidate();
}

void NotchWindow::UpdateHover(int x, int y) {
    const DockHit h = HitDock(x, y);
    bool hh = false;
    if (InputDockReady() && view_ >= 1) {
        float xl, yl;
        ToPillLocal(x, y, xl, yl);
        const DeckRegions R = Deck(sw_.x, sview_.x);
        hh = xl >= R.sx0 && xl <= R.sx1 && yl >= 124.f && yl <= 148.f;
    }
    const bool chipOn = ChipHit(x, y);
    if (chipOn != chipHover_) { chipHover_ = chipOn; StartAnim(); }
    const bool hintChanged = hh != hoverHint_;
    hoverHint_ = hh;
    const bool changed = hintChanged || h.btn != hoverBtn_ || h.tile != hoverTile_ || h.close != hoverClose_ || h.clip != hoverClip_;
    hoverBtn_ = h.btn;
    hoverTile_ = h.tile;
    hoverClose_ = h.close;
    hoverClip_ = h.clip;
    if (changed) Invalidate();
}

void NotchWindow::ClampScroll() {
    const float mx = ShelfMaxPx(view_);
    shelfPosT_ = std::clamp(shelfPosT_, 0.f, mx);
    shelfPos_ = std::clamp(shelfPos_, 0.f, std::max(mx, shelfPosT_));
}

void NotchWindow::AfterRemove() {
    PruneSelection();
    ClampScroll();
    Retarget();
    ClearHover();
    if (shelf_.Empty() && !dragActive_) {  // last file gone: the shelf half slides shut and the clipboard takes the width
        shelfPriority_ = false;
        if (view_ != 0) GoTo(slideIndex_, 0);
    }
    Invalidate();
}

void NotchWindow::OnLButtonDown(int x, int y) {
    if (!expanded_ && BannerClickable()) {  // click on the idle preview: go to the app
        ActivateNotif(notifs_.size() - 1);
        return;
    }
    if (!expanded_) {
        pressing_ = true;
        pulled_ = false;
        pressY_ = y;
        pull_ = 0.f;
        SetCapture(hwnd_);
        return;
    }
    if (editMode_) return;  // Enter / Esc finish the name editor
    if (ChipHit(x, y)) { ActivateNotif(notifs_.size() - 1); return; }
    if (!notifOpen_) {
        const int nav = NavIconAt(x, y);
        if (nav >= 0 && nav != slideIndex_) {
            if (nav == ClipSlide()) GoTo(nav, shelf_.Empty() ? 0 : 1);
            else GoTo(nav, view_);
            return;
        }
    }
    if (BellHit(x, y)) { notifOpen_ ? CloseNotifList() : OpenNotifList(); StartAnim(); return; }
    if (ClearHit(x, y)) { ClearNotifs(); StartAnim(); return; }
    if (notifOpen_) {  // a row opens its app; other clicks do nothing
        const int row = NotifRowAt(x, y);
        if (row >= 0) ActivateNotif((size_t)row);
        return;
    }
    UpdateHover(x, y);
    const DockHit h = HitDock(x, y);
    if (h.btn != DockBtn::None) {
        OnDockButton(h.btn);
    } else if (h.tile >= 0) {
        if (h.close) {
            shelf_.RemoveAt((size_t)h.tile, true);
            AfterRemove();
        } else {
            const uint32_t id = shelf_.Items()[(size_t)h.tile].id;
            pressCtrl_ = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            pressWasSelected_ = sel_.count(id) > 0;
            if (!pressCtrl_ && !pressWasSelected_) {  // pressing an unselected tile selects just it
                sel_.clear();
                sel_.insert(id);
            }
            pressTile_ = h.tile;  // click selects, drag moves the whole selection out
            pressPt_ = POINT{x, y};
            SetCapture(hwnd_);
            Invalidate();
        }
    } else if (h.area) {  // click-and-hold on empty space: rubber-band selection
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        float xl, yl;
        ToPillLocal(x, y, xl, yl);
        const DeckRegions R = Deck(sw_.x, sview_.x);
        mqX0_ = mqX1_ = std::clamp(xl, R.sx0, R.sx1);
        mqY0_ = mqY1_ = std::clamp(yl, 40.f, 120.f);
        mqBase_ = ctrl ? sel_ : std::unordered_set<uint32_t>{};
        sel_ = mqBase_;
        marquee_ = true;
        SetCapture(hwnd_);
        Invalidate();
    } else if (h.clip >= 0) {
        if (shelf_.CopyClip((size_t)h.clip)) {
            flashClip_ = h.clip;
            SetTimer(hwnd_, IDT_FLASH, 450, nullptr);
            Invalidate();
        }
    }
}

void NotchWindow::OnLButtonDblClk(int x, int y) {
    if (expanded_ && !editMode_) {
        const DockHit h = HitDock(x, y);
        if (h.tile >= 0 && !h.close) {
            const ShelfItem& it = shelf_.Items()[(size_t)h.tile];
            if (it.IsZip()) {
                pressTile_ = -1;
                if (GetCapture() == hwnd_) ReleaseCapture();
                std::wstring base = it.Name();
                if (base.size() > 4) base.resize(base.size() - 4);  // strip ".zip"
                BeginEdit(2, base, it.id);
                return;
            }
        }
    }
    OnLButtonDown(x, y);
}

void NotchWindow::OnLButtonUp(int, int) {
    if (marquee_) {
        marquee_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        Invalidate();
        return;
    }
    if (pressTile_ >= 0) {  // click without dragging
        const auto& items = shelf_.Items();
        if (pressTile_ < (int)items.size()) {
            const uint32_t id = items[(size_t)pressTile_].id;
            if (pressCtrl_) {
                if (!sel_.erase(id)) sel_.insert(id);  // Ctrl+click toggles
            } else if (pressWasSelected_ && sel_.size() > 1) {
                sel_.clear();                          // plain click inside a multi-selection narrows it
                sel_.insert(id);
            }
        }
        pressTile_ = -1;
        if (GetCapture() == hwnd_) ReleaseCapture();
        Invalidate();
        return;
    }
    if (!pressing_) return;
    pressing_ = false;
    if (GetCapture() == hwnd_) ReleaseCapture();
    const bool open = (!pulled_ || pull_ >= kPullTrigger) && !expanded_;
    pull_ = 0.f;
    UpdateClickThrough();
    if (open) Expand();
    else Retarget();
}

void NotchWindow::OnDockButton(DockBtn b) {
    switch (b) {
        case DockBtn::Zip:
            if (view_ == 0) break;  // the shelf is hidden
            if ((!sel_.empty() || shelf_.HasZippable()) && !shelf_.ZipBusy()) {
                BeginEdit(1, FileShelf::DefaultZipName(), 0);  // name it first, then Enter creates it
                return;
            }
            break;
        case DockBtn::Snip:
            shelf_.StartSnip();
            Collapse();  // get out of the way of the snipping overlay; the shot is staged when ready
            return;
        case DockBtn::Clear:
            if (view_ >= 1) {  // split and shelf views clear the shelf, the clipboard view clears the clipboard
                shelf_.Clear();
                AfterRemove();
                return;
            }
            shelf_.ClearClips();
            break;
        default:
            break;
    }
    Invalidate();
}

// ---- drag OUT of the dock ------------------------------------------------------------------
void NotchWindow::StartDragOut(int idx) {
    const auto& items = shelf_.Items();
    if (draggingOut_ || idx < 0 || idx >= (int)items.size()) return;
    const uint32_t pressedId = items[(size_t)idx].id;
    if (!sel_.count(pressedId)) {  // dragging an unselected tile drags just it (Ctrl keeps the others)
        if (!pressCtrl_) sel_.clear();
        sel_.insert(pressedId);
    }
    const std::vector<uint32_t> ids = SelectedIds();  // copied: the list may change while the drag runs
    std::vector<std::wstring> paths;
    for (uint32_t id : ids) {
        const int i = shelf_.IndexOfId(id);
        if (i >= 0) paths.push_back(items[(size_t)i].path);
    }
    if (paths.empty()) return;

    pressTile_ = -1;
    if (GetCapture() == hwnd_) ReleaseCapture();
    KillTimer(hwnd_, IDT_HOVER_OUT);
    draggingOut_ = true;
    Invalidate();

    const DWORD effect = FileShelf::DragOut(paths);  // modal; Explorer, browsers, Discord, WhatsApp...

    draggingOut_ = false;
    tracking_ = false;  // the modal loop swallowed our WM_MOUSELEAVE bookkeeping
    if (effect & (DROPEFFECT_COPY | DROPEFFECT_MOVE)) {
        // Each file counts its own successful drops; it leaves the dock after the configured number
        // (default 3) so the same file can be sent to a few places. A cancelled drag counts nothing.
        const int limit = cfg_.autoCleanAfterDrops;
        bool removed = false;
        for (uint32_t id : ids) {
            const int drops = shelf_.BumpDrops(id);
            if (limit > 0 && drops >= limit) {
                const int i = shelf_.IndexOfId(id);
                if (i >= 0) {
                    shelf_.RemoveAt((size_t)i, false);  // temp zips are deleted ~60 s later
                    removed = true;
                }
            }
        }
        if (removed) AfterRemove();
    }
    if (expanded_ && !CursorOverPill()) ArmCollapse();
    Retarget();
    Invalidate();
}

// ---- zip-name editor -----------------------------------------------------------------------
void NotchWindow::BeginEdit(int mode, const std::wstring& text, uint32_t itemId) {
    if (OnClipSlide() && view_ != 2) GoTo(slideIndex_, 2);  // the name field needs the full width
    editMode_ = mode;
    editText_ = text;
    editCaret_ = (int)text.size();
    editSelAll_ = true;  // the first key replaces the suggested name
    editItemId_ = itemId;
    KillTimer(hwnd_, IDT_HOVER_OUT);
    prevFg_ = GetForegroundWindow();
    if (prevFg_ == hwnd_) prevFg_ = nullptr;
    // The pill is normally WS_EX_NOACTIVATE; typing needs keyboard focus, so activate it while editing.
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~(LONG_PTR)WS_EX_NOACTIVATE);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    Invalidate();
}

void NotchWindow::EndEdit(bool commit) {
    if (!editMode_) return;
    const int mode = editMode_;
    editMode_ = 0;  // cleared first: WM_KILLFOCUS below must not re-enter
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_NOACTIVATE);
    if (commit) {
        if (mode == 1) {
            shelf_.StartZip(editText_, SelectedIds());  // selected files only; nothing selected = every file
            sel_.clear();
        } else {
            const int i = shelf_.IndexOfId(editItemId_);
            if (i >= 0) shelf_.RenameZip((size_t)i, editText_);
        }
    }
    if (prevFg_ && IsWindow(prevFg_)) SetForegroundWindow(prevFg_);  // give focus back to the user's app
    prevFg_ = nullptr;
    if (expanded_ && !CursorOverPill()) ArmCollapse();
    Invalidate();
}

void NotchWindow::OnChar(wchar_t ch) {
    if (!editMode_ || ch < 32 || wcschr(L"\\/:*?\"<>|", ch)) return;
    if (editSelAll_) {
        editText_.clear();
        editCaret_ = 0;
        editSelAll_ = false;
    }
    if (editText_.size() < 100) {
        editText_.insert((size_t)editCaret_, 1, ch);
        ++editCaret_;
    }
    Invalidate();
}

void NotchWindow::OnKeyDown(WPARAM vk) {
    if (!editMode_) return;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    auto clearAll = [&] { editText_.clear(); editCaret_ = 0; editSelAll_ = false; };
    switch (vk) {
        case VK_RETURN: EndEdit(true); return;
        case VK_ESCAPE: EndEdit(false); return;
        case VK_BACK:
            if (editSelAll_) clearAll();
            else if (editCaret_ > 0) editText_.erase((size_t)--editCaret_, 1);
            break;
        case VK_DELETE:
            if (editSelAll_) clearAll();
            else if (editCaret_ < (int)editText_.size()) editText_.erase((size_t)editCaret_, 1);
            break;
        case VK_LEFT:  editSelAll_ = false; if (editCaret_ > 0) --editCaret_; break;
        case VK_RIGHT: editSelAll_ = false; if (editCaret_ < (int)editText_.size()) ++editCaret_; break;
        case VK_HOME:  editSelAll_ = false; editCaret_ = 0; break;
        case VK_END:   editSelAll_ = false; editCaret_ = (int)editText_.size(); break;
        default:
            if (ctrl && vk == 'A') {
                editSelAll_ = true;
            } else if (ctrl && vk == 'V') {
                if (OpenClipboard(hwnd_)) {
                    if (HGLOBAL g = GetClipboardData(CF_UNICODETEXT)) {
                        if (const wchar_t* t = static_cast<const wchar_t*>(GlobalLock(g))) {
                            if (editSelAll_) clearAll();
                            for (size_t k = 0; t[k] && k < 100 && editText_.size() < 100; ++k) {
                                if (t[k] < 32 || wcschr(L"\\/:*?\"<>|", t[k])) continue;
                                editText_.insert((size_t)editCaret_++, 1, t[k]);
                            }
                            GlobalUnlock(g);
                        }
                    }
                    CloseClipboard();
                }
            } else {
                return;
            }
    }
    Invalidate();
}

void NotchWindow::OnShelfChanged(bool added) {
    PruneSelection();
    ClampScroll();
    Retarget();
    if (added) {  // a zip finished or a screenshot was staged: show it
        shelfPriority_ = true;
        ShowHint();
        shelfPosT_ = ShelfMaxPx(2);
        if (expanded_ && ClipSlide() >= 0) GoTo(ClipSlide(), 2);
        if (!dormant_ && !expanded_) {
            Expand();
            if (!CursorOverPill()) SetTimer(hwnd_, IDT_HOVER_OUT, 2500, nullptr);
        }
    }
    Invalidate();
}

// Which device sent this wheel message? Windows can say (touchpad / mouse) but some drivers report a touchpad as a
// mouse, so the amount is checked too: a real wheel notch is a whole multiple of 120.
bool NotchWindow::IsTouchpad(int delta) const {
    struct MsgSource { int deviceType; int originId; };
    using Fn = BOOL(WINAPI*)(MsgSource*);
    static const Fn fn = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetCurrentInputMessageSource");
    int src = 0;
    if (fn) {
        MsgSource m{};
        if (fn(&m)) src = m.deviceType;
    }
    dbgSrc_ = src;
    if (src == 16) return true;  // IMDT_TOUCHPAD
    const bool wholeNotch = delta != 0 && std::abs(delta) % WHEEL_DELTA == 0;
    return !wholeNotch;
}

void NotchWindow::OnWheel(int delta, bool horizontal, bool shift) {
    if (!expanded_ || editMode_) return;
    (void)shift;
    const float now = NowSec();
    const bool pad = IsTouchpad(delta);
    dbgDelta_ = delta;
    dbgHoriz_ = horizontal;
    dbgPad_ = pad;
    const float units = (float)(horizontal ? delta : -delta);  // positive = towards the right / further along
    const float mag = std::fabs(units), sgn = units > 0.f ? 1.f : -1.f;

    // One rule for every device: events closer than 0.10 s form one gesture, and a gesture is at most ONE step.
    // The rest of it (a touchpad's fading tail included) is thrown away. A new gesture starts after a quiet gap,
    // or on a clear reversal / a fresh, much stronger push inside the tail.
    const bool quiet = gTail_ < 0.f || now - gTail_ > 0.10f;
    const bool fresh = gMode_ == 2 && pad && ((sgn != gSign_ && mag >= 25.f) || mag > 3.f * gEma_ + 25.f);
    if (quiet || fresh) {
        gT0_ = now;
        gAccum_ = 0.f;
        gMode_ = 0;
        gEma_ = mag;
    } else {
        gEma_ = gEma_ * 0.5f + mag * 0.5f;
    }
    gTail_ = now;

    if (notifOpen_) {  // the list: vertical scrolls it, a horizontal swipe closes it and is used up
        if (!horizontal) {
            notifScrollT_ = std::clamp(notifScrollT_ - (float)delta / (float)WHEEL_DELTA, 0.f, NotifMaxScroll());
            StartAnim();
            return;
        }
        if (gMode_ == 2) return;
        gAccum_ += units;
        if (!pad || std::fabs(gAccum_) >= kSwipeMin) {
            gMode_ = 2;
            gSign_ = sgn;
            CloseNotifList();
            StartAnim();
        }
        return;
    }

    const bool shelfScrollable = InputDockReady() && view_ == 2 && ShelfMaxPx(2) > 0.5f;
    auto scrollShelf = [&](float px) {
        shelfPosT_ = std::clamp(shelfPosT_ + px, 0.f, ShelfMaxPx(2));
        scrollInputT_ = now;
        scrollSnapPending_ = true;
        ClearHover();
        StartAnim();
    };
    if (!horizontal) {
        if (pad) {  // a vertical touchpad swipe only scrolls a long shelf; it never changes slide
            if (shelfScrollable) scrollShelf(units * kPadPx);
            return;
        }
        if (shelfScrollable) {  // mouse wheel on a long shelf: one tile per notch; the start edge moves back to the Split
            const bool atStart = units < 0.f && shelfPosT_ <= 0.5f;
            const bool atEnd = units > 0.f && shelfPosT_ >= ShelfMaxPx(2) - 0.5f;
            if (atEnd) return;  // the shelf is the last stop on this slide
            if (!atStart) { scrollShelf(units / (float)WHEEL_DELTA * 79.f); return; }
            if (now - scrollInputT_ < 0.35f) return;
        }
    }

    if (gMode_ == 2) return;  // this gesture already made its step
    // The shelf holds: leaving it towards Music takes a fresh heavy swipe, never the tail of the one that just arrived
    if (OnClipSlide() && view_ == 2 && sgn > 0.f && lastStepT_ >= 0.f && now - lastStepT_ < 0.6f) return;
    gSign_ = sgn;
    gAccum_ += units;
    // a notch is exact (one event, one step); a touchpad has to travel a real distance, and the Split and the Shelf hold harder
    const float need = pad ? ((OnClipSlide() && view_ >= 1) ? kSwipeMin * kStickySplit : kSwipeMin) : 0.f;
    if (pad && std::fabs(gAccum_) < need) return;
    gMode_ = 2;
    gSpeed_ = std::fabs(gAccum_) / std::max(now - gT0_, 0.016f);
    if (lastStepT_ >= 0.f && now - lastStepT_ < kStepCooldown) return;
    lastStepT_ = now;
    Navigate(gAccum_ > 0.f ? 1 : -1);
    StartAnim();
}

void NotchWindow::ShowContextMenu() {
    HWND prev = GetForegroundWindow();
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (userDnd_ ? MF_CHECKED : 0), 2, L"Do Not Disturb");
    AppendMenuW(m, MF_STRING | (showFps_ ? MF_CHECKED : 0), 6, L"Show FPS");
    AppendMenuW(m, MF_STRING, 3, L"Test notification");
    AppendMenuW(m, MF_STRING | (unread_ ? 0 : MF_GRAYED), 4, L"Mark all read");
    AppendMenuW(m, MF_STRING | (notifHist_ ? 0 : MF_GRAYED), 5, L"Clear notifications");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1, L"Quit mydock");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(hwnd_);
    const UINT id = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    if (prev && prev != hwnd_ && IsWindow(prev)) SetForegroundWindow(prev);  // give focus back
    if (id == 1) PostQuitMessage(0);
    else if (id == 2) { userDnd_ = !userDnd_; StartAnim(); Invalidate(); }
    else if (id == 6) { showFps_ = !showFps_; Invalidate(); }
    else if (id == 3) NotifyArrived();
    else if (id == 4) MarkNotifsRead();
    else if (id == 5) ClearNotifs();
    ArmHoverIfOver();
}

// ------------------------------------------------------------------ notification visuals
void NotchWindow::NotifyArrived() {
    // Test notifications use real apps so the logo and the click-to-open can be tried (Phase 4 feeds AddNotification).
    wchar_t sysDir[MAX_PATH]{}, winDir[MAX_PATH]{};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const std::wstring sys = sysDir, win = winDir;
    const struct { const wchar_t* app; std::wstring target; } apps[] = {
        {L"Notepad", sys + L"\\notepad.exe"},
        {L"Paint", sys + L"\\mspaint.exe"},
        {L"File Explorer", win + L"\\explorer.exe"},
        {L"Calculator", sys + L"\\calc.exe"},
        {L"Task Manager", sys + L"\\taskmgr.exe"},
    };
    static int n = 0;
    const auto& a = apps[n % 5];
    AddNotification(a.app, L"Test notification " + std::to_wstring(++n), a.target);
    if (notifOpen_) { notifs_.back().read = true; notifScrollT_ = 0.f; StartAnim(); return; }  // already looking at it
    ++unread_;
    if (expanded_) { chipT0_ = NowSec(); SetTimer(hwnd_, IDT_CHIP, (UINT)(kChipSec * 1000) + 60, nullptr); }
    notifHist_ = true;
    QueryPerformanceCounter(&notifT0_);
    SyncBanner();
    StartAnim();
}

void NotchWindow::AddNotification(const std::wstring& app, const std::wstring& title, const std::wstring& target) {
    NotifLine nl;
    nl.app = app;
    nl.title = title;
    nl.target = target;
    if (!target.empty()) {
        auto f = appIcons_.find(target);
        if (f == appIcons_.end()) {
            std::vector<uint32_t> px;
            AppIconRef r{0, nullptr};
            if (LoadAppIcon(target, 32, px)) {
                r.key = nextIconKey_++;
                r.px = std::make_shared<const std::vector<uint32_t>>(std::move(px));
            }
            f = appIcons_.emplace(target, r).first;
        }
        nl.iconKey = f->second.key;
        nl.icon = f->second.px;
    }
    notifs_.push_back(std::move(nl));
    if (notifs_.size() > 50) notifs_.erase(notifs_.begin());
}

void NotchWindow::ActivateNotif(size_t i) {
    if (i >= notifs_.size()) return;
    const std::wstring target = notifs_[i].target;
    notifs_[i].read = true;
    unread_ = 0;
    for (const auto& n : notifs_) unread_ += n.read ? 0 : 1;
    if (notifOpen_) CloseNotifList();
    ActivateApp(target);
    StartAnim();
}

int NotchWindow::NotifRowAt(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const float top = 40.f, rowH = 38.f, bottom = sh_.x - 12.f;
    if (!notifOpen_ || yl < top || yl > bottom || xl < 10.f || xl > sw_.x - 10.f) return -1;
    const int i = (int)std::floor((yl - top) / rowH + notifScroll_);
    const int n = (int)notifs_.size();
    return (i < 0 || i >= n) ? -1 : n - 1 - i;
}

float NotchWindow::BannerAlpha() const {
    if (expanded_ || unread_ <= 0 || notifs_.empty() || notifs_.back().read || NotifDnd()) return 0.f;
    const float t = NotifAge();  // the pill widens first (t = 0), then the app icon fades in
    if (t < 0.12f) return 0.f;
    if (t < 0.32f) return (t - 0.12f) / 0.2f;
    if (t < kPreviewSec - 0.2f) return 1.f;
    if (t < kPreviewSec) return 1.f - (t - (kPreviewSec - 0.2f)) / 0.2f;
    return 0.f;
}

bool NotchWindow::BannerClickable() const { return BannerWanted() && NotifAge() > 0.08f; }

bool NotchWindow::ChipWanted() const {
    if (!expanded_ || unread_ <= 0 || notifs_.empty() || notifs_.back().read || NotifDnd() || notifOpen_) return false;
    return chipHover_ || NowSec() - chipT0_ < kChipSec;
}

bool NotchWindow::ChipHit(int x, int y) const {
    if (chipA_ < 0.3f || !expanded_) return false;
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    return std::fabs(xl - (sw_.x - 62.f)) <= 13.f && std::fabs(yl - 20.f) <= 13.f;
}

bool NotchWindow::BannerWanted() const {
    return !expanded_ && !dormant_ && unread_ > 0 && !notifs_.empty() && !notifs_.back().read && !NotifDnd() && NotifAge() < kPreviewSec;
}

void NotchWindow::ArmHoverIfOver() {
    if (expanded_ || dormant_ || (hoverArmed_ && NowSec() - hoverArmT_ <= 1.5f) || !cfg_.expandOnHover || !CursorOverPill()) return;
    hoverArmed_ = true;
    hoverArmT_ = NowSec();
    SetTimer(hwnd_, IDT_HOVER_IN, (UINT)cfg_.hoverDelayMs, nullptr);
}

void NotchWindow::SyncBanner() {
    const bool want = BannerWanted();
    if (want == bannerWide_) return;
    bannerWide_ = want;
    Retarget();
    if (want) ArmHoverIfOver();
}

void NotchWindow::MarkNotifsRead() {
    unread_ = 0;
    for (auto& n : notifs_) n.read = true;
    StartAnim();
}

void NotchWindow::ClearNotifs() {
    unread_ = 0;
    notifHist_ = false;
    notifs_.clear();
    notifScroll_ = notifScrollT_ = 0.f;
    StartAnim();
}

void NotchWindow::OpenNotifList() {
    if (notifOpen_ || !expanded_) return;
    notifOpen_ = true;
    notifScroll_ = notifScrollT_ = 0.f;
    ClearHover();
    StartAnim();
}

void NotchWindow::CloseNotifList() {
    if (!notifOpen_) return;
    notifOpen_ = false;  // opening and closing the list counts as reading it
    MarkNotifsRead();
}

bool NotchWindow::BellHit(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    if (!(unread_ > 0 || notifHist_ || notifOpen_)) return false;
    const float bx = sw_.x - 22.f - (unread_ > 1 ? 18.f : 0.f);  // the count sits left of the bell
    return xl >= bx - 4.f && xl <= sw_.x - 8.f && yl >= 6.f && yl <= 34.f;
}

bool NotchWindow::ClearHit(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    return notifOpen_ && !notifs_.empty() && xl >= sw_.x - 64.f && xl <= sw_.x - 40.f && yl >= 8.f && yl <= 32.f;
}

float NotchWindow::NotifMaxScroll() const {
    return std::max(0.f, (float)notifs_.size() - 3.f);
}

float NotchWindow::NotifAge() const {
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
    if (notifT0_.QuadPart == 0) return 1e6f;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (float)((double)(now.QuadPart - notifT0_.QuadPart) / freq);
}

// Gentle on purpose: a soft pulse on arrival that settles to a faint warm tint (never a spotlight).
float NotchWindow::GlowTarget() const {
    if (unread_ <= 0 || NotifDnd()) return 0.f;
    const float t = NotifAge();
    // Each extra unread notification adds a clear step of light: 0.14, 0.21, 0.28, 0.35, 0.42, capped at 0.45.
    const float steady = std::min(0.14f + 0.07f * (float)(unread_ - 1), 0.45f);
    const float pulse = std::min(steady + 0.22f, 0.6f);  // the arrival flash rides above the steady level
    const float u = std::clamp(t / 0.4f, 0.f, 1.f);
    const float rise = u * u * (3.f - 2.f * u);
    return (steady + (pulse - steady) * std::exp(-t / 0.7f)) * rise;
}

// Damped swing: 22 degrees, 3 swings per second, settles fast. Do Not Disturb swings at 40 %.
float NotchWindow::BellSwing() const {
    const float t = NotifAge();
    if (unread_ <= 0 || t > 1.6f) return 0.f;
    const float amp = 22.f * (NotifDnd() ? 0.4f : 1.f);
    return amp * std::exp(-3.8f * t) * std::sin(6.2831853f * 3.f * t) * 0.0174533f;
}

bool NotchWindow::NotifBusy() const {
    return (unread_ > 0 && (NotifAge() < 0.5f || (NotifAge() > kPreviewSec - 0.3f && NotifAge() < kPreviewSec + 0.1f))) || bannerWide_ != BannerWanted() ||
           std::fabs((ChipWanted() ? 1.f : 0.f) - chipA_) > 0.002f || std::fabs((notifOpen_ ? 1.f : 0.f) - notifOpenAnim_) > 0.002f || std::fabs(notifScrollT_ - notifScroll_) > 0.002f ||
           std::fabs(GlowTarget() - glow_) >= 0.002f || (unread_ > 0 && NotifAge() <= 3.5f);
}

void NotchWindow::ShowHint() {
    hintT0_ = NowSec();
    if (hwnd_) SetTimer(hwnd_, IDT_HINT, 3500, nullptr);
}

int NotchWindow::NavIconAt(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const int count = (int)slideIds_.size();
    if (!expanded_ || count < 2 || sw_.x < kExpW - 8.f) return -1;
    const float gap = 28.f, cy = sh_.x - 15.f;
    const float startX = sw_.x * 0.5f - gap * (count - 1) * 0.5f;
    if (std::fabs(yl - cy) > 13.f) return -1;
    const int i = (int)std::lround((xl - startX) / gap);
    if (i < 0 || i >= count || std::fabs(xl - (startX + i * gap)) > 13.f) return -1;
    return i;
}

float NotchWindow::HintAlpha() const {
    const float t = NowSec() - hintT0_;
    float a = t < 3.6f ? 1.f : (t < 4.0f ? 1.f - (t - 3.6f) / 0.4f : 0.f);
    if (hoverHint_) a = 1.f;
    return a;
}

bool NotchWindow::HintBusy() const {
    const float t = NowSec() - hintT0_;
    return t > 3.4f && t < 4.1f && view_ >= 1;
}

float NotchWindow::NowSec() {
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
    LARGE_INTEGER n;
    QueryPerformanceCounter(&n);
    return (float)((double)n.QuadPart / freq);
}

bool NotchWindow::DropBusy() const {
    return dragActive_ || std::fabs((dragActive_ ? 1.f : 0.f) - dragAnim_) > 0.002f || !ripples_.empty() || !lands_.empty();
}

bool NotchWindow::StepDrop(float dt) {
    const float target = dragActive_ ? 1.f : 0.f;
    dragAnim_ += (target - dragAnim_) * (1.f - std::exp(-dt / 0.08f));
    if (std::fabs(target - dragAnim_) < 0.002f) dragAnim_ = target;
    ripples_.erase(std::remove_if(ripples_.begin(), ripples_.end(),
                                  [&](const DropRipple& r) {
                                      LARGE_INTEGER n;
                                      QueryPerformanceCounter(&n);
                                      static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
                                      return (double)(n.QuadPart - r.t0.QuadPart) / freq > 0.35;
                                  }),
                   ripples_.end());
    for (auto& l : lands_) l.sp.Step(dt);
    lands_.erase(std::remove_if(lands_.begin(), lands_.end(), [](const TileLand& l) { return l.sp.Settled(); }), lands_.end());
    return DropBusy();
}

bool NotchWindow::StepNotif(float dt) {
    SyncBanner();
    {
        const float to = ChipWanted() ? 1.f : 0.f;
        chipA_ += (to - chipA_) * (1.f - std::exp(-dt / 0.10f));
        if (std::fabs(to - chipA_) < 0.004f) chipA_ = to;
    }
    {
        const float to = notifOpen_ ? 1.f : 0.f;
        notifOpenAnim_ += (to - notifOpenAnim_) * (1.f - std::exp(-dt / 0.07f));
        if (std::fabs(to - notifOpenAnim_) < 0.002f) notifOpenAnim_ = to;
        notifScrollT_ = std::clamp(notifScrollT_, 0.f, NotifMaxScroll());
        notifScroll_ += (notifScrollT_ - notifScroll_) * (1.f - std::exp(-dt / 0.06f));
        if (std::fabs(notifScrollT_ - notifScroll_) < 0.002f) notifScroll_ = notifScrollT_;
    }
    const float target = GlowTarget();
    glow_ += (target - glow_) * (1.f - std::exp(-dt / 0.10f));
    if (std::fabs(target - glow_) < 0.002f) glow_ = target;
    return NotifBusy();
}

// ------------------------------------------------------------------ animation / drawing
// ------------------------------------------------------------------ frame pump
// One thread that sleeps until something animates, then wakes the UI once per display refresh (DwmFlush
// returns at every compositor tick, so 60/144/165 Hz all work). It blocks on an event while idle: no polling.
void NotchWindow::EnsurePump() {
    if (pump_.joinable()) return;
    pumpWake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    pumpQuit_ = false;
    pump_ = std::thread([this] { PumpMain(); });
}

void NotchWindow::PumpMain() {
    while (!pumpQuit_) {
        WaitForSingleObject(pumpWake_, INFINITE);
        while (!pumpQuit_ && pumpRun_) {
            if (FAILED(DwmFlush())) Sleep(4);  // no compositor (should not happen on Windows 11): fall back to ~250 Hz sleeps
            if (!framePending_.exchange(true) && !pumpQuit_) PostMessageW(hwnd_, WM_FRAME, 0, 0);
        }
    }
}

void NotchWindow::StopPump() {
    pumpQuit_ = true;
    pumpRun_ = false;
    if (pumpWake_) SetEvent(pumpWake_);
    if (pump_.joinable()) pump_.join();
    if (pumpWake_) { CloseHandle(pumpWake_); pumpWake_ = nullptr; }
}

void NotchWindow::StartAnim() {
    if (dormant_ || !hwnd_) return;
    const bool moving = !(sw_.Settled() && sh_.Settled() && sop_.Settled() && sslide_.Settled() && sview_.Settled() && sext_.Settled()) || ScrollBusy() || HintBusy() || NotifBusy() || DropBusy();
    if (!moving) {
        if (!animating_) RenderNow();
        return;
    }
    if (!animating_) {
        animating_ = true;
        QueryPerformanceCounter(&lastTick_);
        EnsurePump();
        pumpRun_ = true;
        SetEvent(pumpWake_);
    }
}

void NotchWindow::OnAnimTick() {
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)((double)(now.QuadPart - lastTick_.QuadPart) / freq);
    lastTick_ = now;
    if (dt > 0.0005f) fps_ = fps_ <= 0.f ? 1.f / dt : fps_ * 0.9f + (1.f / dt) * 0.1f;
    dt = std::clamp(dt, 0.001f, 0.05f);

    bool moving = false;
    moving |= sw_.Step(dt);
    moving |= sh_.Step(dt);
    moving |= sop_.Step(dt);
    moving |= sslide_.Step(dt);
    moving |= sview_.Step(dt);
    moving |= StepNotif(dt);
    moving |= StepDrop(dt);
    moving |= StepScroll(dt);
    moving |= sext_.Step(dt);
    moving |= HintBusy();
    // a target changed during this tick (the banner widening or narrowing): keep going until it settles
    moving |= !(sw_.Settled() && sh_.Settled() && sext_.Settled() && sview_.Settled() && sslide_.Settled());
    RenderNow();

    if (!moving) {  // velocity is zero everywhere: stop the render loop completely
        pumpRun_ = false;
        animating_ = false;
        if (!expanded_ && !dragActive_) TrimWorkingSet();
    }
}

Scene NotchWindow::BuildScene() const {
    Scene s;
    s.pillW = sw_.x;
    s.pillH = sh_.x;
    const float idle = IdleWidth();
    s.progress = std::clamp((sw_.x - sext_.x - idle) / (kExpW - idle), 0.f, 1.f);
    s.idleExt = sext_.x;
    s.slidePos = sslide_.x;
    s.slideTitles = &slideTitles_;
    s.slideIds = &slideIds_;
    s.shelfCount = (int)shelf_.Items().size();
    s.dragHot = dragActive_;
    s.mic = mic_;
    s.timerText = &timerText_;
    s.unread = unread_;
    s.notifHist = notifHist_;
    s.dnd = NotifDnd();
    s.glow = glow_;
    s.bellRot = BellSwing();
    s.notifOpen = notifOpenAnim_;
    s.notifs = &notifs_;
    s.notifScroll = notifScroll_;
    s.logoA = expanded_ ? chipA_ : BannerAlpha();
    s.logoShrink = expanded_ ? 1.f - chipA_ : 0.f;
    s.logo = (s.logoA > 0.f && !notifs_.empty()) ? &notifs_.back() : nullptr;

    DockScene& d = s.dock;
    d.dragCount = dragCount_;
    d.dragAnim = dragAnim_;
    d.cursorX = dragCx_;
    d.cursorY = dragCy_;
    d.timeSec = NowSec();
    {
        static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
        LARGE_INTEGER n;
        QueryPerformanceCounter(&n);
        for (const DropRipple& r : ripples_) d.ripples.push_back({r.x, r.y, (float)((double)(n.QuadPart - r.t0.QuadPart) / freq)});
        for (const TileLand& l : lands_) d.lands.emplace_back(l.id, l.sp.x / 100.f);
    }
    d.items = &shelf_.Items();
    d.scrollPx = shelfPos_;
    d.chipShift = expanded_ ? chipA_ : 0.f;
    d.hintA = HintAlpha();
    dbgText_.clear();
    if (showFps_) {
        wchar_t b[96];
        swprintf_s(b, L"%.0f fps \u00B7 wheel %d %s %s src %d", fps_, dbgDelta_, dbgHoriz_ ? L"H" : L"V", dbgPad_ ? L"pad" : L"notch", dbgSrc_);
        dbgText_ = b;
    }
    s.debugText = showFps_ ? &dbgText_ : nullptr;
    d.view = sview_.x;
    d.clips = &shelf_.Clips();
    if (expanded_) {
        d.hoverBtn = hoverBtn_;
        d.hoverTile = hoverTile_;
        d.hoverClose = hoverClose_;
        d.hoverClip = hoverClip_;
    }
    d.flashClip = flashClip_;
    d.selected = &sel_;
    d.dragging = draggingOut_;
    d.dropLimit = cfg_.autoCleanAfterDrops;
    d.marquee = marquee_;
    d.marqueeRect = D2D1_RECT_F{std::min(mqX0_, mqX1_), std::min(mqY0_, mqY1_), std::max(mqX0_, mqX1_), std::max(mqY0_, mqY1_)};
    d.zipBusy = shelf_.ZipBusy();
    d.snipArmed = shelf_.SnipArmed();
    d.zippable = !sel_.empty() || shelf_.HasZippable();
    d.edit = editMode_;
    d.editText = &editText_;
    d.editCaret = editCaret_;
    d.editSelAll = editSelAll_;
    return s;
}

// Clip the window to the pill itself. WM_NCHITTEST/HTTRANSPARENT only lets clicks fall through
// to windows of the *same thread*, so without a region the invisible 440x190 window would eat
// clicks meant for other apps (e.g. browser tabs left and right of the pill).
void NotchWindow::UpdateRegion() {
    if (!hwnd_) return;
    const float s = dpi_ / 96.f;
    const int winW = (int)std::lround(kWinW * s);
    const int w = std::min(winW, (int)std::lround(sw_.x * s));
    const int h = (int)std::lround(sh_.x * s);
    const int left = (winW - w) / 2;
    // +1 px of slack on the sides/bottom so DIP->pixel rounding never shaves the pill's border
    const RECT r{std::max(0, left - 1), 0, std::min(winW, left + w + 1), h + 1};
    if (r.left == rgn_.left && r.right == rgn_.right && r.bottom == rgn_.bottom) return;
    rgn_ = r;
    if (HRGN hr = CreateRectRgn(r.left, r.top, r.right, r.bottom))
        SetWindowRgn(hwnd_, hr, FALSE);  // the system owns the region from here on
}

void NotchWindow::RenderNow() {
    if (dormant_ || !hwnd_) return;
    UpdateRegion();
    if (!rend_.Valid() && !rend_.Init(hwnd_, dpi_)) return;
    rend_.SetOpacity(sop_.x);
    const Scene s = BuildScene();
    if (!rend_.Render(s)) {  // device lost: rebuild once and retry
        if (rend_.Init(hwnd_, dpi_)) {
            rend_.SetOpacity(sop_.x);
            rend_.Render(s);
        }
    }
}

// ------------------------------------------------------------------ window proc
LRESULT CALLBACK NotchWindow::WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    }
    auto* self = reinterpret_cast<NotchWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (self && self->hwnd_) return self->Handle(m, w, l);
    return DefWindowProcW(h, m, w, l);
}

LRESULT NotchWindow::Handle(UINT m, WPARAM w, LPARAM l) {
    // File Dock backend: worker-thread results, clipboard updates and its own timers.
    if (m == WM_CLIPBOARDUPDATE || m == WM_SHELF_ZIPDONE || m == WM_SHELF_SNIPFILE ||
        (m == WM_TIMER && w >= 100)) {
        if (shelf_.HandleMessage(m, w, l)) return 0;
    }
    switch (m) {
        case WM_NCHITTEST: {
            if (clickThrough_) return HTTRANSPARENT;
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd_, &p);
            return PointInPill(p) ? HTCLIENT : HTTRANSPARENT;
        }
        case WM_MOUSEACTIVATE:
            return editMode_ ? MA_ACTIVATE : MA_NOACTIVATE;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        case WM_MOUSEMOVE:
            OnMouseMove(GET_X_LPARAM(l), GET_Y_LPARAM(l), w);
            return 0;
        case WM_MOUSELEAVE:
            tracking_ = false;
            if (hoverArmed_) {
                KillTimer(hwnd_, IDT_HOVER_IN);
                hoverArmed_ = false;
            }
            if (ClearHover()) Invalidate();
            if (expanded_ && !pressing_ && !dragActive_ && pressTile_ < 0) ArmCollapse();
            return 0;
        case WM_LBUTTONDOWN:
            OnLButtonDown(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_LBUTTONDBLCLK:
            OnLButtonDblClk(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_LBUTTONUP:
            OnLButtonUp(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_CAPTURECHANGED:
            pressTile_ = -1;
            marquee_ = false;
            if (pressing_) {
                pressing_ = false;
                pull_ = 0.f;
                UpdateClickThrough();
                Retarget();
            }
            return 0;
        case WM_RBUTTONUP:
            if (!editMode_) ShowContextMenu();
            return 0;
        case WM_CHAR:
            if (editMode_) { OnChar((wchar_t)w); return 0; }
            break;
        case WM_KEYDOWN:
            if (editMode_) { OnKeyDown(w); return 0; }
            if (w == VK_ESCAPE && notifOpen_) { CloseNotifList(); StartAnim(); return 0; }
            break;
        case WM_KILLFOCUS:
            if (editMode_) EndEdit(false);  // clicking away cancels the rename
            return 0;
        case WM_MOUSEHWHEEL:
            OnWheel(GET_WHEEL_DELTA_WPARAM(w), true, true);
            return 0;
        case WM_XBUTTONDOWN:  // mouse back / forward buttons: one view left / right
            if (expanded_ && !editMode_ && !notifOpen_) {
                Navigate(GET_XBUTTON_WPARAM(w) == XBUTTON1 ? -1 : 1);
                StartAnim();
            }
            return TRUE;
        case WM_XBUTTONUP:
            return TRUE;
        case WM_MOUSEWHEEL:
            OnWheel(GET_WHEEL_DELTA_WPARAM(w), false, (GET_KEYSTATE_WPARAM(w) & MK_SHIFT) != 0);
            return 0;
        case WM_FRAME:
            if (animating_) OnAnimTick();
            framePending_ = false;  // cleared AFTER the tick: the next frame is only posted one refresh later, so queued input always gets its turn
            return 0;
        case WM_TIMER:
            switch (w) {
                case IDT_ANIM:
                    break;
                case IDT_HOVER_IN:
                    KillTimer(hwnd_, IDT_HOVER_IN);
                    hoverArmed_ = false;
                    // Pill hover can't happen while click-through; strip peek (fullscreen video) can.
                    if (!expanded_ && BannerWanted() && !hoverDeferred_) {  // a preview shows: give 0.5 s to click its logo first
                        hoverDeferred_ = true;
                        hoverArmed_ = true;
                        SetTimer(hwnd_, IDT_HOVER_IN, 500, nullptr);
                        break;
                    }
                    hoverDeferred_ = false;
                    if (!expanded_) Expand();
                    break;
                case IDT_CHIP:
                    KillTimer(hwnd_, IDT_CHIP);
                    StartAnim();
                    break;
                case IDT_HOVER_OUT:
                    KillTimer(hwnd_, IDT_HOVER_OUT);
                    if (expanded_ && !dragActive_ && !pressing_ && !editMode_ && !draggingOut_ && pressTile_ < 0) Collapse();
                    break;
                case IDT_HINT:
                    KillTimer(hwnd_, IDT_HINT);
                    StartAnim();
                    break;
                case IDT_FLASH:
                    KillTimer(hwnd_, IDT_FLASH);
                    flashClip_ = -1;
                    Invalidate();
                    break;
            }
            return 0;
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE:
            Reposition();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ValidateRect(hwnd_, nullptr);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd_, m, w, l);
}

}  // namespace mydock
