#include "NotchWindow.h"

#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "Util.h"

namespace mydock {
using namespace layout;

namespace {
constexpr wchar_t kClass[] = L"MyDockNotchWindow";
constexpr UINT_PTR IDT_ANIM = 1;
constexpr UINT_PTR IDT_HOVER_IN = 2;
constexpr UINT_PTR IDT_HOVER_OUT = 3;
constexpr UINT_PTR IDT_FLASH = 4;
constexpr UINT kCollapseDebounceMs = 300;
constexpr float kPullMax = 40.f;        // rubber-band asymptote (DIP)
constexpr float kPullTrigger = 16.f;    // pull distance that opens the dock on release

float Rubber(float dy) { return kPullMax * (1.f - std::exp(-dy / kPullMax)); }

std::wstring TitleFor(const std::wstring& id) {
    if (id == L"music") return L"Now Playing";
    if (id == L"dock") return L"File Dock";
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
    // The File Dock is never a slide: it opens (exclusively) only while files are staged or dragged in.
    slideIds_.clear();
    for (auto& id : cfg_.EnabledSlides())
        if (id != L"dock") slideIds_.push_back(id);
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
float NotchWindow::IdleWidth() const { return kIdleW + (timerText_.empty() ? 0.f : 50.f); }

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
    expanded_ = true;
    KillTimer(hwnd_, IDT_HOVER_OUT);
    KillTimer(hwnd_, IDT_HOVER_IN);
    hoverArmed_ = false;
    // With an empty dock the user's configured Slide #1 opens; with staged files (or an active
    // drag) DockMode() wins and the slide order is ignored until the dock is cleared.
    slideIndex_ = 0;
    sslide_.x = sslide_.t = 0.f;
    wheelAccum_ = 0;
    UpdateClickThrough();
    Retarget();
}

void NotchWindow::Collapse() {
    if (!expanded_) return;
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
    float tw = expanded_ ? kExpW : IdleWidth();
    float th = expanded_ ? kExpH : kIdleH;
    if (!expanded_ && pull_ > 0.f) {
        th += pull_;
        tw += pull_ * 0.6f;
    }
    sw_.t = tw;
    sh_.t = th;
    sop_.t = TargetOpacity();
    sslide_.t = (float)slideIndex_;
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
            if (guard_.mode != ContextMode::FullscreenVideo) return;  // peek only in fullscreen video
            if (expanded_) { KillTimer(hwnd_, IDT_HOVER_OUT); return; }
            if (cfg_.expandOnHover && !hoverArmed_) {
                hoverArmed_ = true;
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
            if (guard_.mode == ContextMode::FullscreenVideo && !expanded_) Expand();
            break;
    }
}

// ------------------------------------------------------------------ drag & drop (in)
bool NotchWindow::AcceptsDrop() const { return !dormant_ && !draggingOut_; }

void NotchWindow::OnDragEnter() {
    if (!AcceptsDrop()) return;
    dragActive_ = true;  // from now on DockMode() is true: the File Dock hard override
    KillTimer(hwnd_, IDT_HOVER_OUT);
    UpdateClickThrough();
    if (!expanded_) Expand();
    else Retarget();
    Invalidate();
}

void NotchWindow::OnDragLeave() {
    if (!dragActive_) return;
    dragActive_ = false;
    UpdateClickThrough();
    if (expanded_ && !CursorOverPill()) ArmCollapse();  // a following DragEnter (strip -> pill) cancels it
    Retarget();
    Invalidate();
}

void NotchWindow::OnDrop(std::vector<std::wstring>&& paths) {
    dragActive_ = false;
    shelf_.Add(std::move(paths));
    dockTab_ = 0;
    shelfScroll_ = std::max(0, (int)shelf_.Items().size() - kTiles);
    UpdateClickThrough();
    if (!expanded_) Expand();
    if (!CursorOverPill()) ArmCollapse();
    Retarget();
    Invalidate();
}

// ------------------------------------------------------------------ input
bool NotchWindow::ActiveIsDock() const { return DockMode(); }

bool NotchWindow::InputDockReady() const {
    if (!expanded_ || !ActiveIsDock()) return false;
    const float progress = (sw_.x - IdleWidth()) / (kExpW - IdleWidth());
    if (progress < 0.9f) return false;
    return DockMode() || std::fabs(sslide_.x - (float)slideIndex_) < 0.05f;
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
        if (cfg_.expandOnHover && !hoverArmed_) {
            hoverArmed_ = true;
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
    const float s = dpi_ / 96.f;
    const float w = sw_.x;
    const float xl = x / s - (kWinW - w) * 0.5f, yl = y / s;

    if (Contains(TabFilesRect(), xl, yl)) { h.btn = DockBtn::TabFiles; return h; }
    if (Contains(TabClipRect(), xl, yl)) { h.btn = DockBtn::TabClip; return h; }
    if (Contains(ClearBtn(w), xl, yl)) { h.btn = DockBtn::Clear; return h; }
    if (dockTab_ == 0) {
        if (Contains(ZipBtn(w), xl, yl)) { h.btn = DockBtn::Zip; return h; }
        if (Contains(SnipBtn(w), xl, yl)) { h.btn = DockBtn::Snip; return h; }
        const auto& items = shelf_.Items();
        for (int slot = 0; slot < kTiles; ++slot) {
            const int idx = shelfScroll_ + slot;
            if (idx >= (int)items.size()) break;
            if (Contains(TileClose(slot), xl, yl)) { h.tile = idx; h.close = true; return h; }
            if (Contains(Tile(slot), xl, yl)) { h.tile = idx; return h; }
        }
        if (Contains(D2D1_RECT_F{16.f, 40.f, w - 16.f, 131.f}, xl, yl)) h.area = true;
    } else {
        const int n = (int)std::min(shelf_.Clips().size(), FileShelf::kClipSlots);
        for (int i = 0; i < n; ++i)
            if (Contains(ClipRow(w, i), xl, yl)) { h.clip = i; return h; }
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
    mqX1_ = std::clamp(xl, 16.f, sw_.x - 16.f);
    mqY1_ = std::clamp(yl, 40.f, 128.f);
    const float l = std::min(mqX0_, mqX1_), r = std::max(mqX0_, mqX1_);
    const float t = std::min(mqY0_, mqY1_), b = std::max(mqY0_, mqY1_);
    sel_ = mqBase_;
    const auto& items = shelf_.Items();
    for (int slot = 0; slot < kTiles; ++slot) {
        const int idx = shelfScroll_ + slot;
        if (idx >= (int)items.size()) break;
        const D2D1_RECT_F tile = Tile(slot);
        if (tile.left < r && tile.right > l && tile.top < b && tile.bottom > t) sel_.insert(items[(size_t)idx].id);
    }
    Invalidate();
}

void NotchWindow::UpdateHover(int x, int y) {
    const DockHit h = HitDock(x, y);
    const bool changed = h.btn != hoverBtn_ || h.tile != hoverTile_ || h.close != hoverClose_ || h.clip != hoverClip_;
    hoverBtn_ = h.btn;
    hoverTile_ = h.tile;
    hoverClose_ = h.close;
    hoverClip_ = h.clip;
    if (changed) Invalidate();
}

void NotchWindow::ClampScroll() {
    const int maxScroll = std::max(0, (int)shelf_.Items().size() - kTiles);
    shelfScroll_ = std::clamp(shelfScroll_, 0, maxScroll);
}

void NotchWindow::AfterRemove() {
    PruneSelection();
    ClampScroll();
    ClearHover();
    if (shelf_.Empty() && !dragActive_) {  // dock cleared: the normal slide order applies again
        slideIndex_ = 0;
        sslide_.x = sslide_.t = 0.f;
    }
    Invalidate();
}

void NotchWindow::OnLButtonDown(int x, int y) {
    if (!expanded_) {
        pressing_ = true;
        pulled_ = false;
        pressY_ = y;
        pull_ = 0.f;
        SetCapture(hwnd_);
        return;
    }
    if (editMode_) return;  // Enter / Esc finish the name editor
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
        mqX0_ = mqX1_ = std::clamp(xl, 16.f, sw_.x - 16.f);
        mqY0_ = mqY1_ = std::clamp(yl, 40.f, 128.f);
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
        case DockBtn::TabFiles:
        case DockBtn::TabClip:
            dockTab_ = (b == DockBtn::TabFiles) ? 0 : 1;
            ClearHover();
            break;
        case DockBtn::Zip:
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
            if (dockTab_ == 0) {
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
    if (added) {  // a zip finished or a screenshot was staged: show it
        dockTab_ = 0;
        shelfScroll_ = std::max(0, (int)shelf_.Items().size() - kTiles);
        if (!dormant_ && !expanded_) {
            Expand();
            if (!CursorOverPill()) SetTimer(hwnd_, IDT_HOVER_OUT, 2500, nullptr);
        }
    }
    Invalidate();
}

void NotchWindow::OnWheel(int delta, bool horizontal, bool shift) {
    if (!expanded_ || editMode_) return;
    const bool horizGesture = horizontal || shift;
    const int nTiles = (int)shelf_.Items().size();

    // Dock with more files than fit: the plain wheel (or any wheel while the dock override is
    // active) scrolls the tile row instead of switching slides.
    if ((!horizGesture || DockMode()) && ActiveIsDock() && dockTab_ == 0) {
        if (nTiles <= kTiles) return;
        wheelAccum_ += horizontal ? delta : -delta;
        int step = 0;
        while (wheelAccum_ >= WHEEL_DELTA) { ++step; wheelAccum_ -= WHEEL_DELTA; }
        while (wheelAccum_ <= -WHEEL_DELTA) { --step; wheelAccum_ += WHEEL_DELTA; }
        if (!step) return;
        shelfScroll_ += step;
        ClampScroll();
        ClearHover();
        Invalidate();
        return;
    }

    const int n = (int)slideIds_.size();
    if (!horizGesture || DockMode() || n < 2) return;  // dock override locks the slide deck
    wheelAccum_ += horizontal ? delta : -delta;
    int step = 0;
    while (wheelAccum_ >= WHEEL_DELTA) { ++step; wheelAccum_ -= WHEEL_DELTA; }
    while (wheelAccum_ <= -WHEEL_DELTA) { --step; wheelAccum_ += WHEEL_DELTA; }
    if (!step) return;
    slideIndex_ = std::clamp(slideIndex_ + step, 0, n - 1);
    sslide_.t = (float)slideIndex_;
    ClearHover();
    StartAnim();
}

void NotchWindow::ShowContextMenu() {
    HWND prev = GetForegroundWindow();
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (userDnd_ ? MF_CHECKED : 0), 2, L"Do Not Disturb");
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
    else if (id == 3) NotifyArrived();
    else if (id == 4) MarkNotifsRead();
    else if (id == 5) ClearNotifs();
}

// ------------------------------------------------------------------ notification visuals
void NotchWindow::NotifyArrived() {
    ++unread_;
    notifHist_ = true;
    QueryPerformanceCounter(&notifT0_);
    StartAnim();
}

void NotchWindow::MarkNotifsRead() {
    unread_ = 0;
    StartAnim();
}

void NotchWindow::ClearNotifs() {
    unread_ = 0;
    notifHist_ = false;
    StartAnim();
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
    return std::fabs(GlowTarget() - glow_) >= 0.002f || (unread_ > 0 && NotifAge() <= 3.5f);
}

bool NotchWindow::StepNotif(float dt) {
    const float target = GlowTarget();
    glow_ += (target - glow_) * (1.f - std::exp(-dt / 0.10f));
    if (std::fabs(target - glow_) < 0.002f) glow_ = target;
    return NotifBusy();
}

// ------------------------------------------------------------------ animation / drawing
void NotchWindow::StartAnim() {
    if (dormant_ || !hwnd_) return;
    const bool moving = !(sw_.Settled() && sh_.Settled() && sop_.Settled() && sslide_.Settled()) || NotifBusy();
    if (!moving) {
        if (!animating_) RenderNow();
        return;
    }
    if (!animating_) {
        animating_ = true;
        QueryPerformanceCounter(&lastTick_);
        SetTimer(hwnd_, IDT_ANIM, 16, nullptr);
    }
}

void NotchWindow::OnAnimTick() {
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)((double)(now.QuadPart - lastTick_.QuadPart) / freq);
    lastTick_ = now;
    dt = std::clamp(dt, 0.001f, 0.05f);

    bool moving = false;
    moving |= sw_.Step(dt);
    moving |= sh_.Step(dt);
    moving |= sop_.Step(dt);
    moving |= sslide_.Step(dt);
    moving |= StepNotif(dt);
    RenderNow();

    if (!moving) {  // velocity is zero everywhere: stop the render loop completely
        KillTimer(hwnd_, IDT_ANIM);
        animating_ = false;
        if (!expanded_ && !dragActive_) TrimWorkingSet();
    }
}

Scene NotchWindow::BuildScene() const {
    Scene s;
    s.pillW = sw_.x;
    s.pillH = sh_.x;
    const float idle = IdleWidth();
    s.progress = std::clamp((sw_.x - idle) / (kExpW - idle), 0.f, 1.f);
    s.slidePos = sslide_.x;
    s.slideTitles = &slideTitles_;
    s.slideIds = &slideIds_;
    s.dockOverride = DockMode();
    s.dragHot = dragActive_;
    s.mic = mic_;
    s.timerText = &timerText_;
    s.unread = unread_;
    s.notifHist = notifHist_;
    s.dnd = NotifDnd();
    s.glow = glow_;
    s.bellRot = BellSwing();

    DockScene& d = s.dock;
    d.items = &shelf_.Items();
    d.scroll = shelfScroll_;
    d.tab = dockTab_;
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
            break;
        case WM_KILLFOCUS:
            if (editMode_) EndEdit(false);  // clicking away cancels the rename
            return 0;
        case WM_MOUSEHWHEEL:
            OnWheel(GET_WHEEL_DELTA_WPARAM(w), true, true);
            return 0;
        case WM_MOUSEWHEEL:
            OnWheel(GET_WHEEL_DELTA_WPARAM(w), false, (GET_KEYSTATE_WPARAM(w) & MK_SHIFT) != 0);
            return 0;
        case WM_TIMER:
            switch (w) {
                case IDT_ANIM:
                    OnAnimTick();
                    break;
                case IDT_HOVER_IN:
                    KillTimer(hwnd_, IDT_HOVER_IN);
                    hoverArmed_ = false;
                    // Pill hover can't happen while click-through; strip peek (fullscreen video) can.
                    if (!expanded_) Expand();
                    break;
                case IDT_HOVER_OUT:
                    KillTimer(hwnd_, IDT_HOVER_OUT);
                    if (expanded_ && !dragActive_ && !pressing_ && !editMode_ && !draggingOut_ && pressTile_ < 0) Collapse();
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
