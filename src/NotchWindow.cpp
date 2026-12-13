#include "NotchWindow.h"
#include "Update.h"
#include "Version.h"

#include "AppLaunch.h"
#include "AppVolume.h"
#include "PopupMenu.h"
#include "Radios.h"
#include "Convert.h"
#include "Currency.h"
#include "SysControl.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <memory>

#include "Util.h"

namespace mydock {
using namespace layout;

namespace {
constexpr wchar_t kClass[] = L"MyDockNotchWindow";
constexpr UINT_PTR IDT_ANIM = 1;  // unused since the frame pump; kept so old message routes still compile
constexpr UINT WM_FRAME = WM_APP + 1;
constexpr float kSwipeMin = 100.f;      // wheel units of travel before a touchpad swipe counts
constexpr float kStepCooldown = 0.08f; // seconds after a step before the next swipe counts
constexpr float kPreviewSec = 3.0f;    // how long the idle notification preview stays
constexpr float kChipSec = 3.0f;       // how long the logo chip stays beside the bell (longer while hovered)
constexpr UINT_PTR IDT_CHIP = 6;
constexpr UINT_PTR IDT_CLOCK = 7;  // fires once per minute, on the minute
constexpr UINT_PTR IDT_VINYL = 12;  // record spin / bars, ~30 fps, only while the idle music pill shows
constexpr UINT_PTR IDT_MEDIA = 11;  // progress bar redraw, only while the playing Music slide is on screen
constexpr UINT_PTR IDT_TOAST = 9;  // ends a toast
constexpr UINT_PTR IDT_MINI = 10;  // ends the fullscreen mini pill
constexpr float kToastExt = 42.f;   // DIPs the idle pill grows on each side for a toast
constexpr float kMiniSec = 4.0f;
constexpr UINT_PTR IDT_DND = 8;    // ends a timed Do Not Disturb
constexpr UINT WM_TRAY = WM_APP + 20;
static NotchWindow* g_hookSelf = nullptr;  // the notch the low-level mouse hook talks to
constexpr UINT_PTR IDT_MICRO = 22;      // the cursor has rested on the browser sliver: hover opens it, otherwise it swells
constexpr UINT_PTR IDT_PASSTHRU = 21;   // restores the notch after a click was handed to the window underneath
constexpr UINT_PTR IDT_CTRL = 20;        // Control Center slide: live CPU / RAM, once a second while it is on screen
constexpr UINT_PTR IDT_PASTE = 19;       // paste into the app the launcher was opened from
constexpr UINT_PTR IDT_PLHOLD = 17;      // held Phone Link copies are released
constexpr UINT_PTR IDT_NOTIFRESTART = 18;  // re-subscribe to notifications a few seconds after waking from sleep
constexpr UINT_PTR IDT_LAUNCHCONF = 16;  // a pending "press Enter again" runs out
constexpr UINT WM_FILEHITS = WM_APP + 25;  // file search answered
constexpr UINT WM_QUIT_APP = WM_APP + 32;  // the settings app asks mydock to quit (same as the tray's Quit)
constexpr UINT WM_UPDATE = WM_APP + 33;  // the weekly check answered (wparam 1 ok, lparam = new std::wstring* newest tag)
constexpr UINT_PTR IDT_UPDATE = 23;      // one quiet check a while after start-up
constexpr UINT WM_CURRENCY = WM_APP + 31;  // a currency rate arrived (wparam 1 ok, lparam = new std::wstring*: result line or reason)
constexpr UINT WM_CONVERT = WM_APP + 30;  // a file conversion finished (wparam 1 ok, lparam = new std::wstring*: output path or reason)
constexpr UINT WM_BRIGHT = WM_APP + 29;  // brightness worker answered (wparam = percent + 1, 0 = no controllable screen)
constexpr UINT WM_RADIO = WM_APP + 28;  // Wi-Fi / Bluetooth worker finished (see Radios.h)
constexpr UINT WM_RELOAD_CONFIG = WM_APP + 27;  // the settings app saved: re-read the live-applicable settings
constexpr UINT WM_ICONREADY = WM_APP + 26;  // a launcher icon finished loading (lparam = IconDone*)
constexpr UINT WM_LAUNCHIDX = WM_APP + 24;  // the launcher's app index finished (re-run the query)
constexpr int kHotkeyMic = 5;                // RegisterHotKey id: mute / unmute the microphone
constexpr int kHotkeyLauncher = 4;           // RegisterHotKey id: the launcher (Alt+Space)
constexpr UINT WM_NOTIF = WM_APP + 23;  // a notification read by NotifListener (lparam = NotifMsg*)
constexpr float kRollSec = 0.38f;
constexpr float kBannerExt = 34.f;
constexpr float kBannerCardW = 352.f;  // the preview card: logo, sender, up to two lines of the message     // DIPs the idle pill grows on each side for a notification preview
constexpr UINT_PTR IDT_HINT = 5;
constexpr float kPadPx = 0.66f;        // DIPs of shelf scroll per wheel unit (79 DIP tile per 120)
constexpr UINT_PTR IDT_HOVER_IN = 2;
constexpr UINT_PTR IDT_HOVER_OUT = 3;
constexpr UINT_PTR IDT_FLASH = 4;
constexpr int kHotkeyLyrics = 3;     // RegisterHotKey id: lyrics on / off
constexpr int kHotkeyHide = 2;       // RegisterHotKey id: hides / shows the whole notch
constexpr UINT_PTR IDT_TIMER = 15;       // 200 ms while a timer / stopwatch runs
constexpr UINT_PTR IDT_MIC = 14;         // 2.5 s: is an app capturing the mic, and is it muted
constexpr UINT_PTR IDT_MEDIASTALE = 13;  // everything paused for the set time (default 10 min): the Music slide steps aside
constexpr int kHotkeyClipboard = 1;  // RegisterHotKey id: opens the clipboard slide
constexpr UINT kCollapseDebounceMs = 300;
constexpr float kPullMax = 40.f;        // rubber-band asymptote (DIP)
constexpr float kPullTrigger = 16.f;    // pull distance that opens the dock on release

float Rubber(float dy) { return kPullMax * (1.f - std::exp(-dy / kPullMax)); }

std::wstring TitleFor(const std::wstring& id) {
    if (id == L"music") return L"Now Playing";
    if (id == L"clipboard") return L"Files";  // the slide id stays "clipboard" so existing configs keep working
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
    if (std::fabs(x - t) < eps && std::fabs(v) < epsV) {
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

    // Motion Lab numbers (docs/MOTION.md): z = c / (2 sqrt(k))
    sw_.k = sh_.k = 520.f;  // collapse; Retarget() switches to the expand numbers while the notch opens
    sw_.z = sh_.z = 1.009f;
    sop_.k = 260.f; sop_.z = 1.f;
    sslide_.k = 370.f; sslide_.z = 0.988f;
    sview_.k = 370.f; sview_.z = 0.988f;
    // these two move in whole-slide units (one unit = a few hundred pixels): the default 0.05 snap threshold was a visible jump
    sslide_.eps = sview_.eps = 0.0007f;
    sslide_.epsV = sview_.epsV = 0.02f;
    sview_.x = sview_.t = 2.f;
    sext_.k = 520.f; sext_.z = 1.009f;
    sw_.x = sw_.t = IdleWidth();
    sh_.x = sh_.t = kIdleH;
    sop_.x = sop_.t = 1.f;

    shelf_.Init(hwnd_, [this](bool added) { OnShelfChanged(added); });
    shelf_.SetExcludeExes(cfg_.clipExcludeExes);
    ApplyHotkey();
    if (cfg_.trayIcon) AddTray(); else RemoveTray();
    UpdateClock(false);
    OnPower();
    SetTimer(hwnd_, IDT_MIC, 2500, nullptr);
    media_.Start(hwnd_);  // now-playing follows the system media session from here on
    taskbarMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    AddTray();
    UpdateClock(false);
    Reposition();
    RegisterDropWindow(hwnd_, this);
    strip_.Create(hi, this, [this](StripEvent e) { OnStripEvent(e); });
    strip_.Place(monRc_, dpi_, cfg_.offsetX);

    if (cfg_.notifListen) notifListener_.Start(hwnd_, WM_NOTIF);
    launcher_.StartIndex(hwnd_, WM_LAUNCHIDX);  // a short background scan of Start-menu apps and recent files
    if (cfg_.updateCheck) SetTimer(hwnd_, IDT_UPDATE, 30000, nullptr);  // 30 s after start: never slows start-up
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    RenderNow();
    return true;
}

void NotchWindow::Destroy() {
    if (!hwnd_) return;
    if (mouseHook_) { UnhookWindowsHookEx(mouseHook_); mouseHook_ = nullptr; g_hookSelf = nullptr; }
    StopPump();
    KillTimer(hwnd_, IDT_ANIM);
    KillTimer(hwnd_, IDT_HOVER_IN);
    KillTimer(hwnd_, IDT_HOVER_OUT);
    if (editMode_) EndEdit(false);
    if (hotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyClipboard);
    if (hideHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyHide);
    if (micHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyMic);
    if (lyricsHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyLyrics);
    if (launcherHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyLauncher);
    hotkeyOn_ = false;
    RemoveTray();
    KillTimer(hwnd_, IDT_CLOCK);
    KillTimer(hwnd_, IDT_DND);
    notifListener_.Stop();
    launcher_.Stop();
    fileSearch_.Stop();
    {
        { std::lock_guard<std::mutex> g(iconMtx_); iconStop_ = true; }
        iconCv_.notify_all();
        if (iconTh_.joinable()) iconTh_.join();
    }
    media_.Stop();
    KillTimer(hwnd_, IDT_MEDIA);
    KillTimer(hwnd_, IDT_VINYL);
    shelf_.Shutdown();  // deletes temp zips / snips
    strip_.Destroy();
    RevokeDropWindow(hwnd_);
    rend_.Release();
    HWND h = hwnd_;
    hwnd_ = nullptr;
    DestroyWindow(h);
}

void NotchWindow::ApplyConfig(const Config& cfg) {
    const int lastDay = cfg_.lastUpdateDay;  // the settings app knows nothing newer about the update check
    const std::wstring seen = cfg_.updateSeen;
    cfg_ = cfg;
    if (lastDay > cfg_.lastUpdateDay) { cfg_.lastUpdateDay = lastDay; cfg_.updateSeen = seen; }
    RebuildSlides();
    if (!hwnd_) return;
    shelf_.SetExcludeExes(cfg_.clipExcludeExes);
    ApplyHotkey();
    Reposition();
    if (!cfg_.expandOnHover && hoverArmed_) {
        KillTimer(hwnd_, IDT_HOVER_IN);
        hoverArmed_ = false;
    }
    if (cfg_.trayIcon) AddTray(); else RemoveTray();
    UpdateClickThrough();
    UpdateStrip();
    Retarget();
}

void NotchWindow::RebuildSlides() {
    // The clipboard slide (clipboard + file shelf) is always present: it is where staged files live.
    slideIds_.clear();
    for (auto& id : cfg_.EnabledSlides())
        if (id != L"dock" && id != L"launcher") slideIds_.push_back(id);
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

static std::wstring TmFmt(int64_t ms, bool up) {
    int64_t t = up ? ms / 1000 : (ms + 999) / 1000;  // a countdown shows the second it is still in
    if (t < 0) t = 0;
    wchar_t b[24];
    if (t >= 3600) swprintf_s(b, L"%lld:%02lld:%02lld", t / 3600, (t / 60) % 60, t % 60);
    else swprintf_s(b, L"%lld:%02lld", t / 60, t % 60);
    return b;
}

int64_t NotchWindow::TmValueMs() const {
    const int64_t now = (int64_t)GetTickCount64();
    if (tmMode_ == 1) return tmRunning_ ? tmBaseMs_ + (now - tmStartTick_) : tmBaseMs_;
    return tmRunning_ ? std::max<int64_t>(0, tmEndTick_ - now) : tmRemainMs_;
}

bool NotchWindow::TimerSlideShown() const {
    return expanded_ && slideIndex_ >= 0 && slideIndex_ < (int)slideIds_.size() && slideIds_[slideIndex_] == L"clock" &&
           std::fabs(sslide_.x - (float)slideIndex_) < 0.05f;
}

void NotchWindow::TmToggle() {
    if (tmAlert_) TmDismiss();
    const int64_t now = (int64_t)GetTickCount64();
    if (tmMode_ == 1) {
        if (tmRunning_) { tmBaseMs_ += now - tmStartTick_; tmRunning_ = false; }
        else { tmStartTick_ = now; tmRunning_ = true; tmStarted_ = true; }
    } else if (tmRunning_) {
        tmRemainMs_ = std::max<int64_t>(0, tmEndTick_ - now);
        tmRunning_ = false;
    } else {
        if (tmRemainMs_ <= 0) tmRemainMs_ = tmTotalMs_;
        tmEndTick_ = now + tmRemainMs_;
        tmRunning_ = true;
        tmStarted_ = true;
    }
    if (tmRunning_) SetTimer(hwnd_, IDT_TIMER, 200, nullptr); else if (!tmAlert_) KillTimer(hwnd_, IDT_TIMER);
    TmTick();
}

void NotchWindow::TmReset() {
    if (tmAlert_) { TmDismiss(); }
    tmRunning_ = tmStarted_ = false;
    tmBaseMs_ = 0;
    if (tmMode_ == 2) { focusPhase_ = 0; focusRound_ = 1; tmTotalMs_ = FocusLenMs(0); }  // Focus starts over from round 1
    tmRemainMs_ = tmTotalMs_;
    if (!tmAlert_) KillTimer(hwnd_, IDT_TIMER);
    TmTick();
}

int64_t NotchWindow::FocusLenMs(int phase) const {
    const int m = phase == 0 ? cfg_.focusWorkMin : phase == 1 ? cfg_.focusBreakMin : cfg_.focusLongMin;
    return (int64_t)std::max(1, m) * 60000;
}

// Moves Focus to its next block: focus -> break -> focus ... and a long break after the 4th round. `run` keeps it counting.
void NotchWindow::FocusAdvance(bool run) {
    bool finished = false;
    if (focusPhase_ == 0) focusPhase_ = focusRound_ >= 4 ? 2 : 1;
    else if (focusPhase_ == 1) { focusPhase_ = 0; ++focusRound_; }
    else { focusPhase_ = 0; focusRound_ = 1; finished = true; }
    tmTotalMs_ = tmRemainMs_ = FocusLenMs(focusPhase_);
    tmDoneT_ = NowSec();  // a soft pulse on the digits
    if (finished || !run) {
        tmRunning_ = tmStarted_ = false;
        if (!tmAlert_) KillTimer(hwnd_, IDT_TIMER);
    } else {
        tmEndTick_ = (int64_t)GetTickCount64() + tmRemainMs_;
        tmRunning_ = tmStarted_ = true;
        SetTimer(hwnd_, IDT_TIMER, 200, nullptr);
    }
    wchar_t b[48];
    if (finished) wcscpy_s(b, L"Session complete");
    else if (focusPhase_ == 0) swprintf_s(b, L"Focus · round %d", focusRound_);
    else swprintf_s(b, L"%s · %d min", focusPhase_ == 2 ? L"Long break" : L"Break", (int)(tmTotalMs_ / 60000));
    ShowToast(b, IconKind::Hourglass, false, 2.4f);
    if (run && !(userDnd_ || guard_.dnd)) MessageBeep(MB_OK);
}

void NotchWindow::SetTmMode(int m) {
    if (m == tmMode_ || m < 0 || m > 2) return;
    if (tmRunning_) TmToggle();  // pause what was running
    if (tmMode_ == 0) tmSavedTimerMs_ = tmTotalMs_;
    const int old = tmMode_;
    tmMode_ = m;
    if (m == 2) {  // entering Focus: it borrows the countdown, starting from round 1
        focusPhase_ = 0;
        focusRound_ = 1;
        tmStarted_ = false;
        tmTotalMs_ = tmRemainMs_ = FocusLenMs(0);
    } else if (old == 2) {  // leaving it: the plain timer comes back as it was set
        tmStarted_ = false;
        tmTotalMs_ = tmRemainMs_ = tmSavedTimerMs_;
    }
    TmTick();
}

void NotchWindow::TmTick() {
    if (tmRunning_ && tmMode_ == 2 && (int64_t)GetTickCount64() >= tmEndTick_) FocusAdvance(true);  // a block ended: straight into the next
    if (tmRunning_ && tmMode_ == 0 && (int64_t)GetTickCount64() >= tmEndTick_) {  // the countdown reached zero
        tmRunning_ = tmStarted_ = false;
        tmRemainMs_ = tmTotalMs_;
        tmDoneT_ = NowSec();
        tmAlert_ = true;
        tmDoneTick_ = (int64_t)GetTickCount64();
        SetTimer(hwnd_, IDT_TIMER, 200, nullptr);  // keeps the overtime counting
        if (userHidden_) SetUserHidden(false);     // a finished timer outranks "hide the notch": you must see it
        if (mi_.playing) media_.PlayPause();       // the music stops when time is up
        if (!NotifDnd()) MessageBeep(MB_ICONEXCLAMATION);
    }
    if (tmAlert_ && (int64_t)GetTickCount64() - tmDoneTick_ > 300000) TmDismiss();  // nobody came: stop after 5 minutes
    SetTimerText(tmAlert_ ? std::wstring() : (tmStarted_ || tmRunning_) ? TmFmt(TmValueMs(), tmMode_ == 1) : std::wstring());  // the idle pill shows it
    Invalidate();
    StartAnim();
}

void NotchWindow::TmDismiss() {
    tmAlert_ = false;
    if (!tmRunning_) KillTimer(hwnd_, IDT_TIMER);
    TmTick();
}

std::wstring NotchWindow::TmEditText() const {  // microwave style: digits fill in from the right (1 5 0 0 -> 15:00)
    std::wstring d = editText_;
    while (d.size() < 6) d.insert(d.begin(), L'0');
    const int hh = (d[0] - L'0') * 10 + (d[1] - L'0'), mm = (d[2] - L'0') * 10 + (d[3] - L'0'), ss = (d[4] - L'0') * 10 + (d[5] - L'0');
    wchar_t b[24];
    if (hh > 0) swprintf_s(b, L"%d:%02d:%02d", hh, mm, ss); else swprintf_s(b, L"%d:%02d", mm, ss);
    return b;
}

void NotchWindow::TmCommitEdit() {
    std::wstring d = editText_;
    while (d.size() < 6) d.insert(d.begin(), L'0');
    const int64_t hh = (d[0] - L'0') * 10 + (d[1] - L'0'), mm = (d[2] - L'0') * 10 + (d[3] - L'0'), ss = (d[4] - L'0') * 10 + (d[5] - L'0');
    const int64_t ms = ((hh * 60 + mm) * 60 + ss) * 1000;  // minutes and seconds past 59 just add up
    if (ms > 0) { tmTotalMs_ = tmRemainMs_ = ms; }
    TmTick();
}

// The countdown / stopwatch mark on the collapsed pill: tap it to open the Clock & Timer slide.
bool NotchWindow::TmIdleHit(int x, int y) const {
    if (expanded_ || (!tmStarted_ && !tmRunning_) || tmAlert_) return false;
    float xl, yl;
    if (!ToPillLocal(x, y, xl, yl)) return false;
    const float w = sw_.x, pad = unread_ > 0 ? 16.f : 0.f;
    if (MusicIdle()) return xl >= w - sext_.x * 0.5f - 82.f && xl <= w - sext_.x * 0.5f - 32.f;
    return xl >= w - 86.f - pad && xl <= w - 14.f - pad;
}

int NotchWindow::TmHit(int x, int y) const {
    if (!TimerSlideShown()) return 0;
    float xl, yl;
    if (!ToPillLocal(x, y, xl, yl)) return 0;
    const float w = sw_.x, cx = w * 0.5f;
    if (std::fabs(yl - kTmSegCy) <= kTmSegH * 0.5f + 3.f && std::fabs(xl - cx) <= kTmSegW * 0.5f) return 10 + std::clamp((int)((xl - (cx - kTmSegW * 0.5f)) / (kTmSegW / 3.f)), 0, 2);
    if (tmMode_ == 0 && !tmRunning_ && yl >= kTmDigY0 && yl <= kTmDigY1 && std::fabs(xl - cx) <= 90.f) return 4;  // the digits: type a time
    if (std::fabs(yl - kTmCtlY) <= 18.f) {
        if (std::fabs(xl - cx) <= 20.f) return 2;
        if (std::fabs(xl - TmCtlX(w, 0)) <= 31.f) return 1;
        if (tmMode_ == 0 && std::fabs(xl - TmCtlX(w, 2)) <= 31.f) return 3;
        if (tmMode_ == 2 && std::fabs(xl - TmCtlX(w, 2)) <= 31.f) return 5;  // skip to the next block
    }
    if (tmMode_ == 0 && !tmStarted_ && !tmRunning_ && std::fabs(yl - kTmRowY) <= kTmChipH * 0.5f + 3.f)
        for (int i = 0; i < 4; ++i)
            if (xl >= TmChipX(w, i) && xl <= TmChipX(w, i) + kTmChipW) return 20 + i;
    return 0;
}

void NotchWindow::PollMic() {
    if (dormant_) return;
    const MicInfo mi = MicQuery();
    SetMic(!mi.present || !mi.inUse ? MicState::None : mi.muted ? MicState::Muted : MicState::Active);
}

bool NotchWindow::MicDotHit(int x, int y) const {
    if (expanded_ || mic_ == MicState::None) return false;
    float xl, yl;
    if (!ToPillLocal(x, y, xl, yl)) return false;
    float cx, cy;
    if (MusicIdle() && !MiniShown()) { cx = sext_.x * 0.5f + 31.f; cy = kIdleH * 0.5f - 8.5f; }
    else { cx = sw_.x - 14.f - (unread_ > 0 ? 16.f : 0.f); cy = kIdleH * 0.5f; }
    return (xl - cx) * (xl - cx) + (yl - cy) * (yl - cy) <= 10.f * 10.f;
}

void NotchWindow::SetTimerText(const std::wstring& t) {
    if (timerText_ == t) return;
    const bool widthChanged = timerText_.empty() != t.empty();
    timerText_ = t;
    if (widthChanged) Retarget();
    else Invalidate();
}

// ------------------------------------------------------------------ placement
float NotchWindow::IdleWidth() const {
    if (MiniShown()) return 40.f;
    if (MusicIdle()) return LyricsIdleWide() ? lyrIdleW_ : kIdleW + 96.f;  // lyrics mode: the pill breathes to fit each line
    return kIdleW + (timerText_.empty() ? 0.f : 64.f) + (shelf_.Empty() ? 0.f : 16.f);
}  // a little wider with staged files so the tray badge has room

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
    const float winW = (float)std::lround(kWinW * s);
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
    // Opening from the thin browser pill (hover, click, Alt+Space): start growing from a normal idle pill, not from a 5 px sliver,
    // so it appears at once instead of creeping out of nothing.
    if (guard_.mode == ContextMode::BrowserClickThrough) {
        if (sw_.x < IdleWidth()) sw_.x = IdleWidth();
        if (sh_.x < kIdleH) sh_.x = kIdleH;
        sw_.v = std::max(sw_.v, 0.f); sh_.v = std::max(sh_.v, 0.f);
    }
    expanded_ = true;
    if (MediaActive() && !volDrag_) RefreshVolume();  // the player's volume may have changed since we last looked
    UpdateClock(false);
    expandT0_ = NowSec();  // the content appears 90 ms after the pill starts to grow
    KillTimer(hwnd_, IDT_HOVER_OUT);
    KillTimer(hwnd_, IDT_HOVER_IN);
    hoverArmed_ = false;
    // Opens on Music (the first non-clipboard slide). Freshly staged files, or a file being dragged in,
    // open the clipboard slide on the full-width shelf instead, until the user swipes out of it.
    const int clip = ClipSlide();
    if (clip >= 0 && (dragActive_ || (shelfPriority_ && !shelf_.Empty()))) {
        slideIndex_ = clip;
    } else {
        slideIndex_ = HomeSlide();
    }
    view_ = 2;  // the shelf slide is just the shelf; the clipboard is a panel on top of it
    sslide_.x = sslide_.t = (float)slideIndex_;
    sview_.x = sview_.t = (float)view_;
    wheelAccum_ = 0;
    UpdateClickThrough();
    Retarget();
}

void NotchWindow::Collapse() {
    if (!expanded_) return;
    if (launchOpen_ || editMode_ == 4) { launchOpen_ = false; if (editMode_ == 4) EndEdit(false); }
    CloseNotifList();
    clipOpen_ = false;
    volOpen_ = false;
    lyricsOpen_ = false;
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

bool NotchWindow::MicroNow() const {
    return guard_.mode == ContextMode::BrowserClickThrough && !dormant_ && !expanded_ && !hiding_ && !BannerWanted() && !ToastWanted() &&
           !bannerWide_ && !toastWide_ && !dragActive_ && !pressing_ && !tmAlert_ && launchA_ < 0.004f && pull_ <= 0.f && !MiniShown() && editMode_ == 0;
}

float NotchWindow::TargetOpacity() const {
    if (dormant_ || hiding_) return 0.f;
    const bool active = expanded_ || dragActive_ || pressing_;
    switch (guard_.mode) {
        case ContextMode::BrowserClickThrough: return 1.f;
        case ContextMode::FullscreenVideo:     return (active || MiniWanted()) ? 1.f : 0.f;
        default:                               return 1.f;
    }
}

void NotchWindow::Retarget() {
    SyncLyricsOpen();  // the lyrics panel exists only while expanded on the Music slide with media
    const bool card = !expanded_ && bannerWide_ && BannerCard();
    float toastNeed = 0.f;  // the pill grows until the whole message fits: icon + text + a little air (+ the bell's corner)
    if (!expanded_ && toastWide_ && toastKind_ == 0) toastNeed = std::min(36.f + rend_.MeasureToast(toastText_) + 22.f + (unread_ > 0 ? 20.f : 0.f), 420.f);
    const float ext = expanded_ ? 0.f : card ? std::max(2.f * kBannerExt, kBannerCardW - IdleWidth()) : bannerWide_ ? 2.f * kBannerExt
                    : toastWide_ ? std::max(MusicIdle() ? 0.f : 2.f * kToastExt, toastNeed - IdleWidth()) : 0.f;  // over the music pill a short toast stays inside its width
    float tw = expanded_ ? ExpandedW() : IdleWidth() + ext;
    miniHold_ = MiniWanted() || (miniHold_ && guard_.mode == ContextMode::FullscreenVideo && !expanded_ && sop_.x > 0.03f);
    float th = expanded_ ? ExpandedH() : card ? BannerCardH() : (MiniShown() ? 28.f : kIdleH);
    if (hiding_) { tw = IdleWidth() * 0.7f; th = kIdleH * 0.45f; }  // tuck away while fading
    microNow_ = MicroNow();
    if (!microNow_) { microGrown_ = false; microDwell_ = false; KillTimer(hwnd_, IDT_MICRO); }
    else { tw = microGrown_ ? 112.f : 60.f; th = microGrown_ ? 9.f : 5.f; }  // a browser is in front: just a sliver on the top edge
    sext_.t = ext;
    if (!expanded_ && pull_ > 0.f) {
        th += pull_;
        tw += pull_ * 0.6f;
    }
    // expand: k 510, c 55 (z 1.218, no bounce); collapse: k 520, c 46 (z 1.009)
    sw_.k = sh_.k = expanded_ ? 510.f : 520.f;
    sw_.z = sh_.z = expanded_ ? 1.218f : 1.009f;
    sw_.t = tw;
    sh_.t = th;
    UpdateClickThrough();
    UpdateMediaTimer();
    UpdateVinylTimer();
    sop_.t = TargetOpacity();
    sslide_.t = (float)slideIndex_;
    sview_.t = (float)view_;
    StartAnim();
}

LRESULT CALLBACK NotchWindow::MouseHook(int code, WPARAM w, LPARAM l) {
    // Runs before Windows decides which window the press belongs to: the hole is open by the time it does.
    if (code == HC_ACTION && g_hookSelf && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN))
        g_hookSelf->BeginPassThrough(reinterpret_cast<MSLLHOOKSTRUCT*>(l)->pt);
    return CallNextHookEx(nullptr, code, w, l);
}

void NotchWindow::BeginPassThrough(POINT pt) {
    if (!hwnd_ || !clickThrough_ || expanded_) return;
    RECT r{};
    if (!GetWindowRect(hwnd_, &r) || !PtInRect(&r, pt)) return;
    if (!passThru_) {
        SetWindowRgn(hwnd_, CreateRectRgn(0, 0, 0, 0), FALSE);  // an empty window region: nothing here can be hit
        passThru_ = true;
    }
    SetTimer(hwnd_, IDT_PASSTHRU, 40, nullptr);
}

void NotchWindow::UpdateClickThrough() {
    if (!hwnd_) return;
    const bool modeWantsIt = guard_.mode == ContextMode::FullscreenVideo;  // browsers get the sliver instead (see MicroNow)
    const bool want = !dormant_ && modeWantsIt && !expanded_ && !dragActive_ && !pressing_ && !MiniWanted();  // the mini bell can be clicked
    if (want == clickThrough_) return;
    clickThrough_ = want;
    if (want && !mouseHook_) {  // only while the notch is see-through
        g_hookSelf = this;
        mouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, &NotchWindow::MouseHook, GetModuleHandleW(nullptr), 0);
    } else if (!want && mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
        mouseHook_ = nullptr;
        g_hookSelf = nullptr;
        if (passThru_) { passThru_ = false; KillTimer(hwnd_, IDT_PASSTHRU); rgn_ = RECT{-1, -1, -1, -1}; UpdateRegion(); }
    }
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    ex = want ? (ex | WS_EX_TRANSPARENT) : (ex & ~(LONG_PTR)WS_EX_TRANSPARENT);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    if (want && hoverArmed_) {
        KillTimer(hwnd_, IDT_HOVER_IN);
        hoverArmed_ = false;
    }
}

void NotchWindow::UpdateStrip() {
    const bool want = !dormant_ && guard_.mode == ContextMode::FullscreenVideo;
    strip_.Show(want);
    if (want) strip_.Raise();
}

void NotchWindow::ApplyGuard(const GuardState& gs) {
    guard_ = gs;
    if (!hwnd_) return;
    if (gs.mode == ContextMode::Dormant && (launchOpen_ || editMode_ == 4)) { launchRestoreHidden_ = false; launchOpen_ = false; if (editMode_ == 4) EndEdit(false); }  // a fullscreen game starts: the launcher goes
    const bool nowDormant = gs.mode == ContextMode::Dormant || userHidden_;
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
    KillTimer(hwnd_, IDT_CLOCK);
    KillTimer(hwnd_, IDT_MIC);
    mic_ = MicState::None;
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
    sview_.x = sview_.t = 2.f;
    sext_.x = sext_.t = 0.f;
    bannerWide_ = false;
    view_ = 2;
    clipOpen_ = false;
    clipOpenAnim_ = 0.f;
    ShowWindow(hwnd_, SW_HIDE);
    strip_.Show(false);   // no 1px hit target: in-game mouse flicks can never trigger mydock
    rend_.Release();      // drop the D3D/D2D/DComp objects entirely while dormant
    TrimWorkingSet();
}

void NotchWindow::ExitDormant() {
    dormant_ = false;
    SetTimer(hwnd_, IDT_MIC, 2500, nullptr);
    UpdateClock(false);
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
    CloseClipPanel();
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
    {   // files saved from virtual drops (mail, browsers, Office) live in our temp folder: the shelf cleans them up
        wchar_t tmp[MAX_PATH];
        const std::wstring drop = GetTempPathW(MAX_PATH, tmp) ? std::wstring(tmp) + L"mydock_drop\\" : std::wstring();
        std::vector<std::wstring> own, real;
        for (auto& p : paths) (!drop.empty() && _wcsnicmp(p.c_str(), drop.c_str(), drop.size()) == 0 ? own : real).push_back(std::move(p));
        if (!real.empty()) shelf_.Add(std::move(real));
        if (!own.empty()) shelf_.Add(std::move(own), true);
    }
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

// The Music slide with nothing playing is a small "home" notch: the time, day and date and the nav icons.
// (No media code yet, so it is always the idle one; Phase 3 turns this off while something plays.)
// Who owns the notch right now. THE PRIORITY LADDER (highest first); every state below yields to the ones above it:
//   launcher > expanded view > finished-timer alert > fullscreen mini pill > toast (feedback for your own action)
//   > notification card > now-playing pill > clock. A notification that arrives while something above it owns the notch
//   is not lost: it is counted on the bell and waits in the list. "Show FPS" prints the current owner for bug reports.
const wchar_t* NotchWindow::OwnerName() const {
    if (launchOpen_) return L"launcher";
    if (expanded_) return L"expanded";
    if (dormant_) return L"dormant";
    if (tmAlert_) return L"timer-alert";
    if (MiniShown()) return L"mini";
    if (ToastWanted()) return L"toast";
    if (BannerWanted()) return L"notification";
    if (MediaActive()) return L"music";
    return L"clock";
}

bool NotchWindow::MusicIdle() const {
    // Paused keeps the pill too (record wound down, bars flat); 30 idle minutes later MediaActive() lets go of it.
    return MediaActive() && !expanded_ && !dormant_ && !MiniShown() && guard_.mode != ContextMode::FullscreenVideo;
}

// ---- lyrics
bool NotchWindow::AccentBusy() const {
    const bool has = MediaActive() && mi_.accent != 0;
    if (!has) return false;
    const float tr = (float)((mi_.accent >> 16) & 255) / 255.f, tg = (float)((mi_.accent >> 8) & 255) / 255.f, tb = (float)(mi_.accent & 255) / 255.f;
    return std::fabs(tr - accCur_[0]) > 0.004f || std::fabs(tg - accCur_[1]) > 0.004f || std::fabs(tb - accCur_[2]) > 0.004f;
}

void NotchWindow::SyncLyricsOpen() {
    const bool want = lyricsOn_ && expanded_ && MediaActive() && slideIndex_ >= 0 && slideIndex_ < (int)slideIds_.size() &&
                      slideIds_[slideIndex_] == L"music";
    if (want && !lyricsOpen_) volOpen_ = false;
    lyricsOpen_ = want;
}

void NotchWindow::ToggleLyrics() {
    lyricsOn_ = !lyricsOn_;
    if (lyricsOn_) RequestLyrics();
    Retarget();  // the pill widens (or comes back) beside the player
    Invalidate();
    StartAnim();
}

void NotchWindow::RequestLyrics() {
    const std::wstring key = mi_.artist + L"|" + mi_.title;
    if (key == lyrKey_ && lyrState_ != LyricsState::None) return;  // already have (or are fetching) this track's
    lyrKey_ = key;
    lyrLines_.clear();
    idleLyric_.clear();
    idleLyricPrev_.clear();
    lyrIdx_ = -1;
    lyrScroll_ = -1.f;
    lyrState_ = LyricsState::Loading;
    Retarget();
    FetchLyrics(hwnd_, ++lyrGen_, mi_.artist, mi_.title, (int)(mi_.durMs / 1000));
}

void NotchWindow::UpdateLyricsIdx() {
    if (lyrState_ != LyricsState::Ready || lyrLines_.empty()) return;
    const int64_t pos = MediaPosMs() + 250;  // a touch early reads better than late
    int lo = 0, hi = (int)lyrLines_.size() - 1, idx = -1;  // -1: the first line hasn't started yet
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (lyrLines_[(size_t)mid].ms <= pos) { idx = mid; lo = mid + 1; } else hi = mid - 1;
    }
    // The player's clock is not exact: it can report a slightly older time than we had counted. A step back of under two
    // seconds is that jitter, not a seek, so the line stays (otherwise lines flick back and forth, out of order).
    if (!seekDrag_ && lyrIdx_ >= 0 && idx >= 0 && idx < lyrIdx_ && (size_t)lyrIdx_ < lyrLines_.size() && lyrLines_[(size_t)lyrIdx_].ms - pos < 2000) idx = lyrIdx_;
    if (idx != lyrIdx_ || (idx >= 0 && idleLyric_.empty())) {
        idleLyricPrev_ = idleLyric_;
        idleLyric_ = idx >= 0 ? lyrLines_[(size_t)idx].text : std::wstring();
        lyrChangeT_ = NowSec();
        FitIdleLyricWidth();
        StartAnim();  // the roll must finish: without frames it can freeze half-way, with the line stuck too high
    }
    lyrIdx_ = idx;
}

void NotchWindow::FitIdleLyricWidth() {
    // pill = text + art/bars margins (81 px); short lines tighten it, long ones grow up to the cap, then wrap onto a second line
    constexpr float kMin = 276.f, kMax = 404.f;
    float tw = rend_.MeasureIdleLyric(idleLyric_);
    float want = tw > 0.f ? std::clamp(tw + 81.f, kMin, kMax) : kMin;
    if (idleLyric_.empty() || tw <= 0.f) want = kMin;
    if (std::fabs(want - lyrIdleW_) < 6.f) return;  // hysteresis: ignore tiny differences
    lyrIdleW_ = want;
    if (!expanded_ && hwnd_) Retarget();
}

void NotchWindow::RefreshVolume() {
    float v = 0.f;
    volume_ = (MediaActive() && AppVolumeGet(mi_.srcApp, v)) ? v : -1.f;  // -1 dims the button: no audio session to control
}

void NotchWindow::ToggleVolume() {
    if (volOpen_) { volOpen_ = false; }
    else {
        float v = 0.f;
        if (!AppVolumeGet(mi_.srcApp, v)) return;  // that app has no audio session we can reach
        volume_ = v;
        volOpen_ = true;
    }
    Invalidate();
    StartAnim();
}

void NotchWindow::ToggleMute() {
    if (volume_ > 0.01f) { volPreMute_ = volume_; volume_ = 0.f; }
    else volume_ = std::max(volPreMute_, 0.1f);
    AppVolumeSet(mi_.srcApp, volume_);
    Invalidate();
    StartAnim();
}

void NotchWindow::SetVolumeAt(int x) {
    float xl, yl;
    ToPillLocal(x, 0, xl, yl);
    const float pw = PlayerW(lyrAnim_);
    const float f = std::clamp((xl - VolTrackX0(pw)) / (VolX1(pw) - VolTrackX0(pw)), 0.f, 1.f);
    volume_ = f;
    const int64_t now = (int64_t)GetTickCount64();
    if (now - volSetMs_ >= 30) {  // a few updates a second are plenty
        AppVolumeSet(mi_.srcApp, f);
        volSetMs_ = now;
    }
    Invalidate();
    StartAnim();
}

void NotchWindow::SeekTo(int x) {
    float xl, yl;
    ToPillLocal(x, 0, xl, yl);
    const float pw = PlayerW(lyrAnim_);
    const float f = std::clamp((xl - MediaBarX0()) / (MediaBarX1(pw) - MediaBarX0()), 0.f, 1.f);
    seekPosMs_ = (int64_t)(f * (float)mi_.durMs);
    Invalidate();
    StartAnim();
}

void NotchWindow::EndSeek(bool commit) {
    if (!seekDrag_) return;
    seekDrag_ = false;
    if (GetCapture() == hwnd_) ReleaseCapture();
    if (commit && mi_.durMs > 0) {
        media_.SeekMs(seekPosMs_);
        mi_.posMs = seekPosMs_;  // show it at once; the player confirms shortly after
        mi_.stampMs = GetTickCount64();
    }
    Invalidate();
    StartAnim();
}

int64_t NotchWindow::MediaPosMs() const {
    if (seekDrag_) return seekPosMs_;
    int64_t p = mi_.posMs;
    if (mi_.playing && mi_.stampMs) p += (int64_t)(GetTickCount64() - mi_.stampMs);
    if (mi_.durMs > 0) p = std::min(p, mi_.durMs);
    return std::max<int64_t>(0, p);
}

bool NotchWindow::AnyPlaying() const {
    if (mi_.playing) return true;
    for (const auto& m : msrc_) if (m.playing) return true;
    return false;
}

int NotchWindow::MediaHit(int x, int y, float* frac) const {
    if (!expanded_ || !MediaActive() || slideIndex_ < 0 || slideIndex_ >= (int)slideIds_.size() || slideIds_[slideIndex_] != L"music") return 0;
    if (std::fabs(sslide_.x - (float)slideIndex_) > 0.05f) return 0;
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const float w = sw_.x, pw = PlayerW(lyrAnim_);
    if (volOpen_ && volAnim_ > 0.5f && std::fabs(yl - kMedCtlY) <= 14.f && xl >= VolX0(pw) - 8.f && xl <= VolX1(pw) + 8.f) {
        if (xl < VolX0(pw) + 26.f) return 202;  // the mute switch
        if (frac) *frac = std::clamp((xl - VolTrackX0(pw)) / (VolX1(pw) - VolTrackX0(pw)), 0.f, 1.f);
        return 201;
    }
    for (int i = 0; i < 7; ++i) {
        if (volOpen_ && i >= 1 && i <= 5) continue;  // hidden under the slider
        const float dx = xl - MediaCtlX(pw, i), dy = yl - MediaCtlY(i);
        const float r = (i == 0 || i == 6) ? 15.f : 20.f;
        if (dx * dx + dy * dy <= r * r) return 100 + i;
    }
    if (std::fabs(yl - kMedBarY) <= 9.f && xl >= MediaBarX0() - 6.f && xl <= MediaBarX1(pw) + 6.f) {
        if (frac) *frac = std::clamp((xl - MediaBarX0()) / (MediaBarX1(pw) - MediaBarX0()), 0.f, 1.f);
        return 200;
    }
    if (msrc_.size() > 1 && yl >= kMedSrcY - 2.f && yl <= kMedSrcY + kMedSrcH + 2.f) {  // the player pills: 400+i show it, 420+i play/pause it
        const int n = (int)std::min<size_t>(3, msrc_.size());
        for (int i = 0; i < n; ++i) {
            const float x0 = MediaSrcX(pw, n, i), wd = MediaSrcW(pw, n);
            if (xl >= x0 && xl <= x0 + wd) return (xl >= x0 + wd - 24.f ? 420 : 400) + i;
        }
    }
    if (xl >= kMedTextX - 8.f && xl <= pw - 52.f && yl >= 20.f && yl <= 50.f && !mi_.srcApp.empty()) return 300;  // title
    if (lyricsOpen_ && lyrAnim_ > 0.6f && lyrState_ == LyricsState::Ready && xl >= LyricsX0(pw) - 6.f && xl <= LyricsX1(w) + 6.f) {
        const int c = (int)std::floor(lyrScroll_ + 0.5f);
        for (int j = c - 2; j <= c + 2; ++j) {
            if (j < 0 || j >= (int)lyrLines_.size()) continue;
            const float yc = kLyrCy + ((float)j - lyrScroll_) * kLyrRow;
            if (std::fabs(yl - yc) <= kLyrRow * 0.5f && yc > 14.f && yc < 136.f) return 1000 + j;
        }
    }
    return 0;
}

void NotchWindow::OnMediaChanged() {
    const MediaInfo prev = mi_;
    mi_ = media_.Get();
    const std::vector<MediaSource> prevSrc = msrc_;
    msrc_ = media_.Sources();
    bool srcChanged = prevSrc.size() != msrc_.size();
    for (size_t i = 0; !srcChanged && i < msrc_.size(); ++i)
        srcChanged = prevSrc[i].id != msrc_[i].id || prevSrc[i].playing != msrc_[i].playing || prevSrc[i].selected != msrc_[i].selected || prevSrc[i].title != msrc_[i].title;
    const bool visible = srcChanged || prev.active != mi_.active || prev.playing != mi_.playing || prev.title != mi_.title ||
                         prev.artist != mi_.artist || prev.artGen != mi_.artGen || prev.canPlay != mi_.canPlay ||
                         prev.canNext != mi_.canNext || prev.canPrev != mi_.canPrev;
    // everything paused for a while (Settings: 2 / 5 / 10 / 30 minutes or never): the Music slide steps aside until something plays again
    const bool anyPlaying = AnyPlaying();
    if (anyPlaying || prev.title != mi_.title) {
        KillTimer(hwnd_, IDT_MEDIASTALE);
        if (mediaStale_) { mediaStale_ = false; Retarget(); }
    }
    if (mi_.active && !anyPlaying && cfg_.mediaStaleMin > 0 && (anyPlayingPrev_ || prev.title != mi_.title || !prev.active))
        SetTimer(hwnd_, IDT_MEDIASTALE, (UINT)cfg_.mediaStaleMin * 60u * 1000u, nullptr);
    anyPlayingPrev_ = anyPlaying;
    if (prev.active && mi_.active && prev.title != mi_.title && !prev.title.empty()) {  // needle drop: old words leave, new arrive, the record flicks
        trkPrevTitle_ = prev.title;
        trkPrevArtist_ = prev.artist;
        trackT_ = NowSec();
        if (MusicIdle()) vinylVel_ = std::max(vinylVel_, 1000.f);  // the record whirls: the label swaps while it blurs past
    }
    if (prev.active && mi_.active && prev.artGen != mi_.artGen && NowSec() - trackT_ < 4.f) {  // new thumbnail: swap it at top speed
        artSwapT_ = NowSec();
        if (MusicIdle()) vinylVel_ = std::max(vinylVel_, 1000.f);
        StartAnim();
    }
    if (lyricsOn_ && MediaActive() && (prev.title != mi_.title || prev.artist != mi_.artist)) RequestLyrics();
    if (visible && MediaActive() && !volDrag_) RefreshVolume();
    if (visible) Retarget();  // full size <-> clock, and the idle pill's width, depend on this
    if (visible || expanded_) {
        Invalidate();
        StartAnim();
    }
}

void NotchWindow::UpdateVinylTimer() {
    if (!hwnd_) return;
    const bool want = MusicIdle() && (mi_.playing || vinylVel_ > 1.f || playA_ > 0.01f);  // paused: only while it winds down
    if (want == vinylTimer_) return;
    vinylTimer_ = want;
    if (want) {
        meterTicks_ = 0;
        level_ = 0.f;
        lastVinylT_ = NowSec();
        if (mi_.playing) playA_ = 1.f;
        meter_.Open(mi_.srcApp);
        SetTimer(hwnd_, IDT_VINYL, 33, nullptr);
    } else {
        KillTimer(hwnd_, IDT_VINYL);
        meter_.Close();
    }
}

void NotchWindow::UpdateMediaTimer() {
    if (!hwnd_) return;
    const bool want = expanded_ && !dormant_ && MediaActive() && mi_.playing && slideIndex_ >= 0 &&
                      slideIndex_ < (int)slideIds_.size() && slideIds_[slideIndex_] == L"music";
    const UINT ms = lyricsOpen_ ? 200 : 500;
    if (want == mediaTimer_ && (!want || ms == mediaTimerMs_)) return;
    mediaTimer_ = want;
    mediaTimerMs_ = want ? ms : 0;
    if (want) SetTimer(hwnd_, IDT_MEDIA, ms, nullptr);
    else KillTimer(hwnd_, IDT_MEDIA);
}

bool NotchWindow::HomeIdle() const {
    return slideIndex_ >= 0 && slideIndex_ < (int)slideIds_.size() && slideIds_[slideIndex_] == L"music" && !notifOpen_ && !MediaActive();
}
float NotchWindow::ExpandedW() const {
    if (launchOpen_) return kLnW;  // the launcher stretches the notch sideways
    if (HomeIdle()) return kCompactW;
    return lyricsOpen_ ? kPlayerWLyr + kLyricsPanelW : kExpW;
}
float NotchWindow::ExpandedH() const {
    if (launchOpen_) return LnHeight(LauncherEmptyView(), launchRecentN_, (int)launchRows_.size());  // grows and shrinks with the results
    if (notifOpen_) return kNotifH;  // the list is taller than the slides
    return HomeIdle() ? kCompactH : kExpH;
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
    if (clipPos_ != clipPosT_) {
        clipPos_ += (clipPosT_ - clipPos_) * (1.f - std::exp(-dt / 0.06f));
        if (std::fabs(clipPosT_ - clipPos_) < 0.3f) clipPos_ = clipPosT_;
    }
    return shelfPos_ != shelfPosT_ || scrollSnapPending_ || clipPos_ != clipPosT_;
}

float NotchWindow::ClipMaxPx() const {
    return std::max(0.f, ClipContentH(shelf_.Clips()) - (kClipBottom - kClipTop));
}

void NotchWindow::ClampClip() {
    const float mx = ClipMaxPx();
    clipPosT_ = std::clamp(clipPosT_, 0.f, mx);
    clipPos_ = std::clamp(clipPos_, 0.f, std::max(mx, clipPosT_));
}

int NotchWindow::TilesVisible() const {
    const DeckRegions r = Deck(kExpW, (float)view_);
    return TilesFit(r.sx0, r.sx1);
}

void NotchWindow::GoTo(int slide, int view) {
    const int n = (int)slideIds_.size();
    if (n == 0) return;
    (void)view;  // no more views: the shelf slide is always the shelf
    volOpen_ = false;
    // leaving the shelf slide hands the notch back to Music on its next opening
    if (slideIndex_ == ClipSlide() && slide != slideIndex_) shelfPriority_ = false;
    if (slide != slideIndex_) CloseClipPanel();
    slideIndex_ = std::clamp(slide, 0, n - 1);
    view_ = 2;
    wheelAccum_ = 0;
    ClearHover();
    ClampScroll();
    Retarget();
}

void NotchWindow::Navigate(int step) {
    if (!step) return;
    GoTo(slideIndex_ + (step > 0 ? 1 : -1), 2);  // one slide per step, no sub-views any more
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
    if (microNow_ && !expanded_ && !microDwell_ && !microGrown_) {  // resting on the sliver: after a moment it opens (hover) or swells (click mode)
        microDwell_ = true;
        SetTimer(hwnd_, IDT_MICRO, cfg_.expandOnHover ? (UINT)cfg_.hoverDelayMs + 250u : 450u, nullptr);
    }
    const float s = dpi_ / 96.f;
    if (volDrag_) {
        if (!(keys & MK_LBUTTON)) {
            volDrag_ = false;
            if (GetCapture() == hwnd_) ReleaseCapture();
            AppVolumeSet(mi_.srcApp, volume_);
        } else SetVolumeAt(x);
        return;
    }
    if (seekDrag_) {
        if (!(keys & MK_LBUTTON)) EndSeek(true);
        else SeekTo(x);
        return;
    }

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
    if (ctrlDrag_) {
        if (!(keys & MK_LBUTTON)) { ctrlDrag_ = false; if (GetCapture() == hwnd_) ReleaseCapture(); }
        else SetSysVolAt(x);
        return;
    }
    if (ctrlBrDrag_) {
        if (!(keys & MK_LBUTTON)) { ctrlBrDrag_ = false; if (GetCapture() == hwnd_) ReleaseCapture(); }
        else SetBrightAt(x);
        return;
    }
    if (OnControlsSlide() && !notifOpen_) {
        const int c = CtrlHitAt(x, y);
        if (c != ctrlHover_) { ctrlHover_ = c; Invalidate(); }
    } else if (ctrlHover_ != -1) { ctrlHover_ = -1; Invalidate(); }
    if (notifOpen_) UpdateNotifHover(x, y);
    if (pressLn_ >= 0) {  // a launcher file row is held: far enough = drag the file out
        if (!(keys & MK_LBUTTON)) { pressLn_ = -1; if (GetCapture() == hwnd_) ReleaseCapture(); return; }
        const int thr = std::max(4, GetSystemMetrics(SM_CXDRAG));
        const int dx = x - pressPt_.x, dy = y - pressPt_.y;
        if (dx * dx + dy * dy > thr * thr) {
            const int i = pressLn_;
            pressLn_ = -1;
            if (GetCapture() == hwnd_) ReleaseCapture();
            if (i < (int)launchItems_.size()) {
                const std::wstring real = ResolveShortcut(launchItems_[(size_t)i].target);
                if (GetFileAttributesW(real.c_str()) != INVALID_FILE_ATTRIBUTES) FileShelf::DragOut({real});
            }
        }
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
    const bool changed = hoverBtn_ != DockBtn::None || hoverTile_ != -1 || hoverClose_ || hoverClip_ != -1 || hoverClipPin_;
    hoverBtn_ = DockBtn::None;
    hoverTile_ = -1;
    hoverClose_ = false;
    hoverClip_ = -1;
    hoverClipPin_ = false;
    return changed;
}

NotchWindow::DockHit NotchWindow::HitDock(int x, int y) const {
    DockHit h;
    if (!InputDockReady()) return h;
    const float w = sw_.x;
    const float wb = w - 26.f * (expanded_ ? chipA_ : 0.f);  // header buttons make room for the chip
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const bool panel = clipOpen_;
    const DeckRegions R = Deck(w, panel ? 0.f : sview_.x);

    if (Contains(ClipIconBtn(), xl, yl)) { h.btn = DockBtn::Clip; return h; }
    if (Contains(ClearBtn(wb), xl, yl)) { h.btn = DockBtn::Clear; return h; }
    if (panel) {  // the clipboard panel: pause button + rows
        if (PauseVisible(R) && Contains(PauseBtn(kHdrX), xl, yl)) { h.btn = DockBtn::Pause; return h; }
        const auto& clips = shelf_.Clips();
        if (yl >= kClipTop && yl < kClipBottom) {
            for (size_t i = 0; i < clips.size(); ++i) {
                const D2D1_RECT_F r = ClipRowIn(R.cx0, R.cx1, clips, i, clipPos_);
                if (!Contains(r, xl, yl)) continue;
                h.clip = (int)i;
                h.clipPin = Contains(ClipPinIn(r), xl, yl);
                return h;
            }
        }
        return h;
    }
    if (!shelf_.Empty() && Contains(SelectBtn(wb), xl, yl)) { h.btn = DockBtn::Select; return h; }
    if (Contains(SnipBtn(wb), xl, yl)) { h.btn = DockBtn::Snip; return h; }
    if (Contains(ZipBtn(wb), xl, yl)) { h.btn = DockBtn::Zip; return h; }
    if (xl >= R.split) {  // shelf
        const auto& items = shelf_.Items();
        const int fit = TilesFit(R.sx0, R.sx1);
        const float frac = std::fmod(std::max(0.f, shelfPos_), 79.f);
        const int first = (int)(std::max(0.f, shelfPos_) / 79.f);
        if (xl >= R.sx0 && xl <= R.sx1) {
            for (int slot = 0; slot <= fit; ++slot) {
                const int idx = first + slot;
                if (idx >= (int)items.size()) break;
                if (!selectMode_ && Contains(TileCloseIn(R.sx0 - frac, slot), xl, yl)) { h.tile = idx; h.close = true; return h; }
                if (Contains(TileIn(R.sx0 - frac, slot), xl, yl)) { h.tile = idx; return h; }
            }
        }
        if (!items.empty() && Contains(D2D1_RECT_F{R.sx0, 40.f, R.sx1, 124.f}, xl, yl)) h.area = true;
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
    const bool changed = hintChanged || h.btn != hoverBtn_ || h.tile != hoverTile_ || h.close != hoverClose_ || h.clip != hoverClip_ || h.clipPin != hoverClipPin_;
    hoverBtn_ = h.btn;
    hoverTile_ = h.tile;
    hoverClose_ = h.close;
    hoverClip_ = h.clip;
    hoverClipPin_ = h.clipPin;
    if (changed) Invalidate();
}

void NotchWindow::ClampScroll() {
    const float mx = ShelfMaxPx(view_);
    shelfPosT_ = std::clamp(shelfPosT_, 0.f, mx);
    shelfPos_ = std::clamp(shelfPos_, 0.f, std::max(mx, shelfPosT_));
}

void NotchWindow::AfterRemove() {
    PruneSelection();
    if (shelf_.Empty()) selectMode_ = false;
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
    if (microNow_ && !expanded_) {  // the sliver: a click opens the notch only once it has swelled; before that it is just a sliver
        if (microGrown_) { microGrown_ = false; Expand(); }
        return;
    }
    if (editMode_ == 4) {  // the launcher: a click on a row runs it
        const int hit = LauncherHit(x, y);
        if (hit >= 0 && launchItems_[(size_t)hit].kind == LKind::File && !(GetKeyState(VK_CONTROL) & 0x8000)) {
            LauncherSelect(hit);  // runs on release; pulling instead drags the file onto the shelf / into another app
            pressLn_ = hit;
            pressPt_ = {x, y};
            SetCapture(hwnd_);
            return;
        }
        if (hit >= 0) { LauncherSelect(hit); LauncherRun(hit, (GetKeyState(VK_CONTROL) & 0x8000) != 0); }
        return;
    }
    if (LauncherDoorHit(x, y)) { OpenLauncher(); return; }
    if (MicDotHit(x, y)) { MicToggleMute(); PollMic(); return; }  // the mic dot is a mute switch
    if (editMode_ == 3) { EndEdit(true); return; }  // any click while typing a time sets it
    if (tmAlert_ && !expanded_) { TmDismiss(); return; }  // tap the pill to silence the finished timer
    if (TmIdleHit(x, y)) {  // tap the countdown mark: open the Clock & Timer slide
        const auto it = std::find(slideIds_.begin(), slideIds_.end(), std::wstring(L"clock"));
        if (it != slideIds_.end()) { Expand(); GoTo((int)(it - slideIds_.begin()), 2); StartAnim(); }
        return;
    }
    if (const int tc = TmHit(x, y)) {
        switch (tc) {
            case 4:
                if (tmAlert_) TmDismiss();
                BeginEdit(3, L"", 0);
                break;
            case 1: TmReset(); break;
            case 2: TmToggle(); break;
            case 3:
                tmTotalMs_ += 60000;
                if (tmRunning_) tmEndTick_ += 60000; else tmRemainMs_ += 60000;
                TmTick();
                break;
            case 5: FocusAdvance(tmRunning_); TmTick(); break;
            case 10: case 11: case 12: SetTmMode(tc - 10); break;
            default:
                if (tc >= 20 && tc < 24) { tmTotalMs_ = tmRemainMs_ = (int64_t)kTmPresets[tc - 20] * 60000; TmTick(); }
        }
        return;
    }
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
            GoTo(nav, 2);
            return;
        }
    }
    if (!notifOpen_ && MediaActive()) {
        float frac = 0.f;
        const int mh = MediaHit(x, y, &frac);
        if (mh >= 400 && mh <= 422) {  // a player pill
            const size_t i = (size_t)(mh >= 420 ? mh - 420 : mh - 400);
            if (i < msrc_.size()) {
                if (mh >= 420) media_.PlayPauseSource(msrc_[i].id);
                else if (!msrc_[i].selected) media_.Select(msrc_[i].id);
            }
            return;
        }
        switch (mh) {
            case 100: ToggleLyrics(); return;
            case 101: if (mi_.canShuffle) media_.SetShuffle(!mi_.shuffle); return;
            case 102: media_.Prev(); return;
            case 103: media_.PlayPause(); return;
            case 104: media_.Next(); return;
            case 105: if (mi_.canRepeat) media_.SetRepeat(mi_.repeat == 0 ? 2 : mi_.repeat == 2 ? 1 : 0); return;  // off -> list -> one -> off
            case 106: ToggleVolume(); return;
            case 300:  // the title: jump to the app that is playing
                if (AppBringToFront(mi_.srcApp, mi_.title)) Collapse();
                return;
            case 202: ToggleMute(); return;
            case 201:  // volume slider: press sets, drag adjusts
                volDrag_ = true;
                SetCapture(hwnd_);
                SetVolumeAt(x);
                return;
            case 200:
                if (mi_.durMs > 0) {  // press = jump there, then drag to scrub; the player is told on release
                    seekDrag_ = true;
                    seekPosMs_ = (int64_t)(frac * (float)mi_.durMs);
                    SetCapture(hwnd_);
                    Invalidate();
                    StartAnim();
                }
                return;
            default: {
                if (BellHit(x, y) || ClearHit(x, y)) break;  // the bell sits over the lyrics: it must not seek the song
                const int code = MediaHit(x, y, &frac);
                if (code >= 1000) {  // a lyric line: jump the song there
                    const int j = code - 1000;
                    if (j >= 0 && j < (int)lyrLines_.size()) {
                        media_.SeekMs(lyrLines_[(size_t)j].ms);
                        mi_.posMs = lyrLines_[(size_t)j].ms;
                        mi_.stampMs = GetTickCount64();
                        UpdateLyricsIdx();
                        Invalidate();
                        StartAnim();
                    }
                    return;
                }
                break;
            }
        }
    }
    if (BellHit(x, y)) { notifOpen_ ? CloseNotifList() : OpenNotifList(); StartAnim(); return; }
    if (SilentHit(x, y)) {
        if (userDnd_) { ClearDnd(); ShowToast(L"Do Not Disturb off", IconKind::Bell, false, 1.6f); }
        else SetDnd(0);
        StartAnim();
        Invalidate();
        return;
    }
    if (ClearHit(x, y)) { ClearNotifs(); StartAnim(); return; }
    if (notifOpen_) {  // a row opens its app; other clicks do nothing
        int part = 0;
        const int row = NotifRowAt(x, y, &part);
        if (row < 0) return;
        const NRow r = nrows_[(size_t)row];
        if (part == 1) {  // dismiss: a stack's goes for the whole stack
            if (r.kind == 1) DismissApp(notifs_[r.ni].app); else DismissNotif(r.ni);
        } else if (part == 2) ShowNotifMenu((int)r.ni);
        else if (part == 3) ToggleStack((size_t)row);               // the count chip: show / hide the rest of the stack
        else if (r.kind == 1 && !r.open) ToggleStack((size_t)row);  // a folded stack: tap to see every message
        else ActivateNotif(r.ni);                                   // a message (also the top one of an open stack): open its app
        return;
    }
    if (OnControlsSlide()) {
        const int c = CtrlHitAt(x, y);
        if (c == 100) { ctrlDrag_ = true; SetCapture(hwnd_); SetSysVolAt(x); return; }
        if (c == 103) { ctrlBrDrag_ = true; SetCapture(hwnd_); SetBrightAt(x); return; }
        if (c == 101) { SysMuteToggle(); RefreshCtrl(true); return; }
        if (c == 102) { CtrlTileAction(11); return; }
        if (c >= 0) { CtrlTileAction(c); return; }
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
            if (GetKeyState(VK_CONTROL) & 0x8000) selectMode_ = true;  // Ctrl+click is the same as the Select button: one kind of selection
            pressCtrl_ = selectMode_;  // Select mode: a click toggles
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
        if (h.clipPin) {
            shelf_.TogglePin((size_t)h.clip);  // the row jumps to its new place
            ClampClip();
            ClearHover();
            UpdateHover(x, y);
            Invalidate();
        } else {
            PasteClip((size_t)h.clip);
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
    if (pressLn_ >= 0) {  // a launcher file row was clicked, not pulled: open it
        const int i = pressLn_;
        pressLn_ = -1;
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (launchOpen_) LauncherRun(i, false);
        return;
    }
    if (ctrlBrDrag_) {
        ctrlBrDrag_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        return;
    }
    if (ctrlDrag_) {
        ctrlDrag_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        return;
    }
    if (volDrag_) {
        volDrag_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        AppVolumeSet(mi_.srcApp, volume_);  // the final value, whatever the throttle skipped
        return;
    }
    if (seekDrag_) { EndSeek(true); return; }
    if (marquee_) {
        marquee_ = false;
        if (!sel_.empty()) selectMode_ = true;  // a rubber-band selection shows the checkboxes too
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

// Click on a clipboard row: put it on the clipboard and press Ctrl+V in the app that was in front (the notch never
// takes focus). The notch closes afterwards; hold Shift while clicking to keep it open.
void NotchWindow::PasteClip(size_t i) {
    const bool keepOpen = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    HWND fg = GetForegroundWindow();
    if (!shelf_.CopyClip(i)) return;
    const bool canPaste = fg && fg != hwnd_ && IsWindow(fg) && IsWindowVisible(fg);
    if (canPaste) {
        INPUT in[8]{};
        int n = 0;
        auto key = [&](WORD vk, bool up) {
            in[n].type = INPUT_KEYBOARD;
            in[n].ki.wVk = vk;
            in[n].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
            ++n;
        };
        if (keepOpen) key(VK_SHIFT, true);  // a held Shift would turn Ctrl+V into "paste as plain text"
        key(VK_CONTROL, false);
        key('V', false);
        key('V', true);
        key(VK_CONTROL, true);
        if (keepOpen) key(VK_SHIFT, false);
        SendInput((UINT)n, in, sizeof(INPUT));
    }
    flashClip_ = (int)i;
    flashPasted_ = canPaste;
    SetTimer(hwnd_, IDT_FLASH, 450, nullptr);
    if (canPaste && !keepOpen) Collapse();
    Invalidate();
}

namespace {
// "Ctrl+Alt+V" -> modifiers + virtual key. Returns false for anything it does not understand.
bool ParseHotkey(const std::wstring& s, UINT& mods, UINT& vk) {
    mods = MOD_NOREPEAT;
    vk = 0;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t e = s.find(L'+', pos);
        if (e == std::wstring::npos) e = s.size();
        const std::wstring p = ToLower(s.substr(pos, e - pos));
        if (p == L"ctrl" || p == L"control") mods |= MOD_CONTROL;
        else if (p == L"alt") mods |= MOD_ALT;
        else if (p == L"shift") mods |= MOD_SHIFT;
        else if (p == L"win") mods |= MOD_WIN;
        else if (p.size() == 1 && iswalnum(p[0])) vk = (UINT)towupper(p[0]);
        else if (p == L"space") vk = VK_SPACE;
        else if (p.size() >= 2 && p[0] == L'f' && iswdigit(p[1])) {
            const int k = _wtoi(p.c_str() + 1);
            if (k >= 1 && k <= 24) vk = (UINT)(VK_F1 + k - 1);
        } else if (!p.empty()) return false;
        pos = e + 1;
    }
    return vk != 0 && (mods & ~(UINT)MOD_NOREPEAT) != 0;
}
}  // namespace

void NotchWindow::ApplyHotkey() {
    if (!hwnd_) return;
    if (hotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyClipboard);
    if (hideHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyHide);
    if (micHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyMic);
    if (lyricsHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyLyrics);
    if (launcherHotkeyOn_) UnregisterHotKey(hwnd_, kHotkeyLauncher);
    hotkeyOn_ = hideHotkeyOn_ = lyricsHotkeyOn_ = launcherHotkeyOn_ = micHotkeyOn_ = false;
    UINT mods = 0, vk = 0;
    if (ParseHotkey(cfg_.clipboardHotkey, mods, vk)) hotkeyOn_ = RegisterHotKey(hwnd_, kHotkeyClipboard, mods, vk) != 0;  // taken by another app: skipped quietly
    if (ParseHotkey(cfg_.hideHotkey, mods, vk)) hideHotkeyOn_ = RegisterHotKey(hwnd_, kHotkeyHide, mods, vk) != 0;
    if (ParseHotkey(cfg_.lyricsHotkey, mods, vk)) lyricsHotkeyOn_ = RegisterHotKey(hwnd_, kHotkeyLyrics, mods, vk) != 0;
    if (ParseHotkey(cfg_.micMuteHotkey, mods, vk)) micHotkeyOn_ = RegisterHotKey(hwnd_, kHotkeyMic, mods, vk) != 0;
    if (ParseHotkey(cfg_.launcherHotkey, mods, vk)) launcherHotkeyOn_ = RegisterHotKey(hwnd_, kHotkeyLauncher, mods, vk) != 0;
}

void NotchWindow::OnClipHotkey() {
    const int clip = ClipSlide();
    if (dormant_ || clip < 0) return;
    if (expanded_ && OnClipSlide() && clipOpen_) { Collapse(); return; }
    shelfPriority_ = false;
    if (!expanded_) Expand();
    GoTo(clip, 2);
    OpenClipPanel();
    if (!CursorOverPill()) SetTimer(hwnd_, IDT_HOVER_OUT, 8000, nullptr);  // opened from the keyboard: closes by itself if left alone
}

void NotchWindow::OnDockButton(DockBtn b) {
    switch (b) {
        case DockBtn::Clip:
            clipOpen_ ? CloseClipPanel() : OpenClipPanel();
            StartAnim();
            return;
        case DockBtn::Zip:
            if (clipOpen_) break;
            if ((!sel_.empty() || shelf_.HasZippable()) && !shelf_.ZipBusy()) {
                BeginEdit(1, FileShelf::DefaultZipName(), 0);  // name it first, then Enter creates it
                return;
            }
            break;
        case DockBtn::Snip:
            if (clipOpen_) break;
            if (shelf_.SnipArmed()) { shelf_.CancelSnip(); break; }  // a second click cancels the wait
            shelf_.StartSnip();
            Collapse();  // get out of the way of the snipping overlay; the shot is staged when ready
            return;
        case DockBtn::Pause:
            shelf_.SetPaused(!shelf_.Paused());
            break;
        case DockBtn::Select:
            if (!clipOpen_ && !shelf_.Empty()) {
                selectMode_ = !selectMode_;
                if (!selectMode_) sel_.clear();  // leaving Select deselects everything
            }
            break;
        case DockBtn::Clear:
            if (!clipOpen_) {  // the shelf clears the shelf, the clipboard panel clears the clipboard
                shelf_.Clear();
                AfterRemove();
                return;
            }
            shelf_.ClearClips();
            ClampClip();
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

// ---- launcher ------------------------------------------------------------------------------------------
float NotchWindow::LauncherScrollWant() const {
    return editText_.empty() ? 0.f : (float)std::clamp(launchTop_, 0, std::max(0, (int)launchRows_.size() - kLnRowsVis));
}

// Moves the selection and keeps it inside the 7 visible rows: past the last one the list scrolls up (the top row leaves).
void NotchWindow::LauncherSelect(int i) {
    const int n = (int)launchRows_.size();
    i = std::clamp(i, 0, std::max(n - 1, 0));
    launchSel_ = (float)i;
    if (i < launchTop_) launchTop_ = i;
    if (i > launchTop_ + kLnRowsVis - 1) launchTop_ = i - (kLnRowsVis - 1);
    for (int k = launchTop_; k < std::min((int)launchRows_.size(), launchTop_ + kLnRowsVis + 2); ++k)  // icons for rows about to scroll in
        if (!launchRows_[(size_t)k].icon.iconKey) {
            const LItem& li = launchItems_[(size_t)k];
            if (li.kind == LKind::App) FillIcon(li.target, launchRows_[(size_t)k].icon);
            else if (li.kind == LKind::File) FillIcon(L"T|" + li.target, launchRows_[(size_t)k].icon);
        }
    launchConfirm_ = -1;
    launchAct_ = 0;
    LauncherActHint();
    StartAnim();
    Invalidate();
}

void NotchWindow::FillIcon(const std::wstring& target, NotifLine& out) {
    out.target = target;
    if (target.empty()) return;
    auto f = appIcons_.find(target);
    if (f != appIcons_.end()) {
        out.iconKey = f->second.key;
        out.icon = f->second.px;
        return;
    }
    AskIcon(target);  // not cached: the row shows a placeholder until WM_ICONREADY
}

void NotchWindow::AskIcon(const std::wstring& target) {
    if (!iconAsked_.insert(target).second) return;
    {
        std::lock_guard<std::mutex> g(iconMtx_);
        iconQ_.push_back(target);
    }
    if (!iconTh_.joinable()) iconTh_ = std::thread([this] { IconWorker(); });
    iconCv_.notify_one();
}

void NotchWindow::IconWorker() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (;;) {
        std::wstring t;
        {
            std::unique_lock<std::mutex> g(iconMtx_);
            iconCv_.wait(g, [this] { return iconStop_ || !iconQ_.empty(); });
            if (iconStop_) break;
            t = std::move(iconQ_.front());
            iconQ_.pop_front();
        }
        auto* d = new IconDone{t, {}, false};
        d->ok = t.compare(0, 2, L"T|") == 0 ? LoadThumb(t.substr(2), 32, d->px) : LoadAppIcon(t, 32, d->px);
        if (!PostMessageW(hwnd_, WM_ICONREADY, 0, reinterpret_cast<LPARAM>(d))) delete d;
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

void NotchWindow::OpenLauncher() {
    if (launchOpen_) return;
    // a real fullscreen game / video blocks it; a notch you hid yourself does not
    if (guard_.mode == ContextMode::Dormant || guard_.mode == ContextMode::FullscreenVideo) return;
    if (editMode_) EndEdit(false);
    launchRestoreHidden_ = userHidden_ || hiding_;  // when it closes, the notch tucks away again
    if (userHidden_ || hiding_) SetUserHidden(false);
    if (dormant_) return;
    CloseNotifList();
    launchFromCollapsed_ = !expanded_;
    if (!expanded_) Expand();
    if (!launcher_.Indexing() && (!launcher_.Ready() || GetTickCount64() - launcher_.IndexedAt() > 600000)) launcher_.StartIndex(hwnd_, WM_LAUNCHIDX);
    Launcher::SetWebPrefixes(cfg_.webPrefixes);
    fileSearch_.SetFolders(cfg_.EffectiveSearchFolders());
    fileSearch_.Start(hwnd_, WM_FILEHITS);
    fileSearch_.Touch();
    fileHits_.clear();
    fileHitsFor_.clear();
    launchOpen_ = true;
    launchT0_ = launchPopT_ = NowSec();
    launchEmptyPrev_ = true;
    launchTop_ = 0;
    BeginEdit(4, L"", 0);
    editSelAll_ = false;
    launchSel_ = launchSelPos_ = 0.f;
    launchScrollPos_ = 0.f;
    launchConfirm_ = -1;
    launchBrowse_.clear();
    LauncherQuery();
    Retarget();
    StartAnim();
}

// Closes the launcher. `collapse`: the notch folds away too (after launching something). EndEdit decides the rest:
// back to hidden if it was hidden, back to the idle notch if it was opened from there or you clicked away.
void NotchWindow::CloseLauncher(bool collapse) {
    if (!launchOpen_ && editMode_ != 4) return;
    launchCollapseOnClose_ = collapse;
    launchOpen_ = false;
    if (editMode_ == 4) EndEdit(false);
    else { launchCollapseOnClose_ = false; if (collapse) Collapse(); Retarget(); StartAnim(); }
}

// ---- the launcher learns: what you typed -> what you then launched (and at what time of day) ----------------------
namespace {
struct LearnRec { int total = 0, b[4] = {0, 0, 0, 0}; std::wstring q, target; };

bool ParseLearn(const std::wstring& s, LearnRec& r) {
    size_t pos = 0;
    int* f[5] = {&r.total, &r.b[0], &r.b[1], &r.b[2], &r.b[3]};
    for (int i = 0; i < 5; ++i) {
        const size_t bar = s.find(L'|', pos);
        if (bar == std::wstring::npos) return false;
        *f[i] = _wtoi(s.substr(pos, bar - pos).c_str());
        pos = bar + 1;
    }
    const size_t bar = s.find(L'|', pos);
    if (bar == std::wstring::npos) return false;
    r.q = s.substr(pos, bar - pos);
    r.target = s.substr(bar + 1);
    return !r.q.empty() && !r.target.empty();
}

std::wstring FormatLearn(const LearnRec& r) {
    return std::to_wstring(r.total) + L"|" + std::to_wstring(r.b[0]) + L"|" + std::to_wstring(r.b[1]) + L"|" + std::to_wstring(r.b[2]) + L"|" +
           std::to_wstring(r.b[3]) + L"|" + r.q + L"|" + r.target;
}

int DayBucket() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return st.wHour / 6;
}

std::wstring LearnQuery(const std::wstring& typed) {
    std::wstring q;
    for (wchar_t c : typed) if (!iswspace(c) || (!q.empty() && q.back() != L' ')) q.push_back(c == L'|' ? L' ' : (wchar_t)towlower(c));
    while (!q.empty() && q.back() == L' ') q.pop_back();
    return q;
}
}  // namespace

// Called when you launch an app from the launcher: remember "typed X -> got Y" (and the hour of day).
void NotchWindow::LauncherLearn(const std::wstring& typed, const std::wstring& target) {
    const std::wstring q = LearnQuery(typed);
    if (q.empty() || target.empty()) return;
    auto& L = cfg_.launcherLearn;
    const int bk = DayBucket();
    for (auto& s : L) {
        LearnRec r;
        if (ParseLearn(s, r) && r.q == q && r.target == target) { ++r.total; ++r.b[bk]; s = FormatLearn(r); return; }
    }
    LearnRec r;
    r.total = 1;
    r.b[bk] = 1;
    r.q = q;
    r.target = target;
    L.push_back(FormatLearn(r));
    if (L.size() > 300) {  // forget the weakest
        size_t worst = 0;
        int wv = 1 << 30;
        for (size_t i = 0; i < L.size(); ++i) { LearnRec x; if (!ParseLearn(L[i], x)) { worst = i; break; } if (x.total < wv) { wv = x.total; worst = i; } }
        L.erase(L.begin() + (long)worst);
    }
}

// How much higher an app ranks because of what you did before with this text (and at this time of day).
int NotchWindow::LauncherLearnBoost(const std::wstring& typed, const std::wstring& target) const {
    const std::wstring q = LearnQuery(typed);
    if (q.empty()) return 0;
    const int bk = DayBucket();
    int boost = 0;
    for (const auto& s : cfg_.launcherLearn) {
        LearnRec r;
        if (!ParseLearn(s, r) || r.target != target) continue;
        if (r.q == q) boost += std::min(600, r.total * 120) + std::min(240, r.b[bk] * 60);
        else if (r.q.compare(0, q.size(), q) == 0) boost += std::min(300, r.total * 60) + std::min(120, r.b[bk] * 30);  // typed "c", used to type "ch"
    }
    return std::min(boost, 900);
}

// "c: words" -> true, `words` = what to find inside files
static bool ContentQuery(const std::wstring& t, std::wstring* words) {
    size_t a = 0;
    while (a < t.size() && iswspace(t[a])) ++a;
    if (t.size() < a + 2 || (t[a] != L'c' && t[a] != L'C') || t[a + 1] != L':') return false;
    if (words) {
        *words = t.substr(a + 2);
        while (!words->empty() && iswspace(words->front())) words->erase(words->begin());
        while (!words->empty() && iswspace(words->back())) words->pop_back();
    }
    return true;
}

static bool ClipModeQuery(const std::wstring& t) {
    size_t a = 0;
    while (a < t.size() && iswspace(t[a])) ++a;
    return a < t.size() && t[a] == L'>';
}

// ---- launcher query helpers: pasted links / paths, typed filters, a folder's newest files
static std::wstring LowerW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

static std::wstring TrimQuotes(const std::wstring& in) {
    size_t a = 0, b = in.size();
    while (a < b && iswspace(in[a])) ++a;
    while (b > a && iswspace(in[b - 1])) --b;
    if (b - a >= 2 && in[a] == L'"' && in[b - 1] == L'"') { ++a; --b; }  // "Copy as path" adds quotes
    return in.substr(a, b - a);
}

// C:\..., \\server\..., file:///C:/...  (only when it really exists, so a stray "a:b" is still a search)
static bool LooksLikePath(const std::wstring& t, std::wstring& path) {
    std::wstring p = t;
    if (p.size() > 8 && _wcsnicmp(p.c_str(), L"file:///", 8) == 0) {
        std::wstring d;
        for (size_t i = 8; i < p.size(); ++i) {
            if (p[i] == L'%' && i + 2 < p.size() + 0 && iswxdigit(p[i + 1]) && iswxdigit(p[i + 2])) {
                d.push_back((wchar_t)wcstol(p.substr(i + 1, 2).c_str(), nullptr, 16));
                i += 2;
            } else d.push_back(p[i] == L'/' ? L'\\' : p[i]);
        }
        p = d;
    }
    const bool drive = p.size() >= 3 && iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/');
    const bool unc = p.size() > 3 && p[0] == L'\\' && p[1] == L'\\';
    if (!drive && !unc) return false;
    for (auto& c : p) if (c == L'/') c = L'\\';
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    path = p;
    return true;
}

// https://..., www..., or a real domain (github.com/x). Not "notes.txt" or "v1.2": the last label must be a known TLD.
static bool LooksLikeUrl(const std::wstring& t, std::wstring& url) {
    if (t.empty() || t.size() > 2000) return false;
    for (wchar_t c : t) if (iswspace(c) || c < 32) return false;
    const std::wstring l = LowerW(t);
    if (l.compare(0, 8, L"https://") == 0 || l.compare(0, 7, L"http://") == 0) { url = t; return l.size() > 8; }
    size_t he = l.find_first_of(L"/?#");
    std::wstring host = l.substr(0, he == std::wstring::npos ? l.size() : he);
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos) host.resize(colon);
    if (host.empty() || host.front() == L'.' || host.back() == L'.') return false;
    const size_t lastDot = host.find_last_of(L'.');
    if (lastDot == std::wstring::npos) return false;
    for (wchar_t c : host) if (!(iswalnum(c) || c == L'-' || c == L'.')) return false;
    const bool www = host.compare(0, 4, L"www.") == 0;
    static const wchar_t* kTld[] = {L"com", L"org", L"net", L"io", L"dev", L"app", L"co", L"in", L"edu", L"gov", L"ai", L"me", L"tv", L"xyz",
                                    L"uk", L"de", L"fr", L"jp", L"ca", L"au", L"us", L"info", L"biz", L"gg", L"ly", L"to", L"so", L"sh", L"cloud",
                                    L"tech", L"online", L"site", L"store", L"news", L"ru", L"br", L"es", L"it", L"nl", L"se", L"ch"};
    const std::wstring tld = host.substr(lastDot + 1);
    bool ok = www && !tld.empty();
    for (const wchar_t* k : kTld) if (tld == k) ok = true;
    if (!ok) return false;
    url = L"https://" + t;
    return true;
}

struct QFilter {
    bool active = false, folderOnly = false;
    std::wstring q, ext, in;  // q = what is left to search; ext "pdf"; in = part of a folder path
    bool Allows(const FileHit& h) const {
        if (folderOnly && !h.isDir) return false;
        if (!ext.empty()) {
            if (h.isDir) return false;
            const size_t dot = h.name.find_last_of(L'.');
            if (dot == std::wstring::npos || LowerW(h.name.substr(dot + 1)) != ext) return false;
        }
        if (!in.empty() && LowerW(h.path).find(L"\\" + in) == std::wstring::npos) return false;
        return true;
    }
};

// "pdf study", "folder study", "in:downloads study": the first word narrows what kind of thing to look for.
static QFilter ParseFilters(const std::wstring& text) {
    QFilter f;
    std::vector<std::wstring> w;
    std::wstring cur;
    for (wchar_t c : text) {
        if (iswspace(c)) { if (!cur.empty()) { w.push_back(cur); cur.clear(); } }
        else cur.push_back(c);
    }
    if (!cur.empty()) w.push_back(cur);
    static const wchar_t* kExt[] = {L"pdf", L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"txt", L"md", L"csv", L"png", L"jpg", L"jpeg",
                                    L"gif", L"mp4", L"mkv", L"mp3", L"zip", L"rar", L"7z", L"exe", L"msi", L"iso", L"psd", L"svg", L"json"};
    std::vector<std::wstring> rest;
    bool lead = true;
    for (const std::wstring& x : w) {
        const std::wstring l = LowerW(x);
        if (l.compare(0, 3, L"in:") == 0 && l.size() > 3) { f.in = l.substr(3); continue; }
        if (lead && f.ext.empty() && !f.folderOnly) {
            if (l == L"folder" || l == L"folders" || l == L"dir") { f.folderOnly = true; continue; }
            const std::wstring e = l[0] == L'.' ? l.substr(1) : l;
            bool isExt = false;
            for (const wchar_t* k : kExt) if (e == k) isExt = true;
            if (isExt) { f.ext = e; continue; }
        }
        lead = false;
        rest.push_back(x);
    }
    if (rest.empty() || (f.ext.empty() && !f.folderOnly && f.in.empty())) return QFilter{};
    f.active = true;
    for (size_t i = 0; i < rest.size(); ++i) { if (i) f.q += L' '; f.q += rest[i]; }
    return f;
}

struct FolderFile { std::wstring name, path; };

// The newest few files directly inside a folder (cached for the folder you are still typing about).
static std::vector<FolderFile> RecentFilesIn(const std::wstring& dir, size_t n) {
    static std::wstring cachedDir;
    static ULONGLONG cachedAt = 0;
    static std::vector<FolderFile> cached;
    if (_wcsicmp(cachedDir.c_str(), dir.c_str()) == 0 && GetTickCount64() - cachedAt < 15000) return cached;
    struct E { std::wstring name; ULONGLONG t; };
    std::vector<E> all;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE) {
        int seen = 0;
        do {
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
            ULARGE_INTEGER u;
            u.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            u.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            all.push_back({fd.cFileName, u.QuadPart});
        } while (FindNextFileW(h, &fd) && ++seen < 3000);
        FindClose(h);
    }
    std::sort(all.begin(), all.end(), [](const E& a, const E& b) { return a.t > b.t; });
    cached.clear();
    for (size_t i = 0; i < all.size() && i < n; ++i) cached.push_back({all[i].name, dir + L"\\" + all[i].name});
    cachedDir = dir;
    cachedAt = GetTickCount64();
    return cached;
}

void NotchWindow::LauncherQuery(bool resetSel) {
    launchClipMode_ = false;
    // a late answer (file results) must not move the row you are on: remember it and find it again afterwards
    std::wstring keepKey;
    int keepOff = 0;
    if (!resetSel) {
        const int c = (int)std::lround(launchSel_);
        if (c >= 0 && c < (int)launchItems_.size()) {
            keepKey = launchItems_[(size_t)c].target + L"\x1f" + launchItems_[(size_t)c].title + L"\x1f" + std::to_wstring((int)launchItems_[(size_t)c].kind);
            keepOff = c - launchTop_;
        }
    }
    bool empty = true;
    for (wchar_t c : editText_) if (!iswspace(c)) { empty = false; break; }
    launchItems_.clear();
    launchRecentN_ = 0;
    if (!launchBrowse_.empty()) {  // Tab > Browse folder: the folder's own list, typing filters it
        fileSearch_.Cancel();
        std::wstring f = editText_;
        for (auto& c : f) c = (wchar_t)towlower(c);
        while (!f.empty() && iswspace(f.back())) f.pop_back();
        {  // first row: where you are, Enter goes up
            LItem up;
            up.kind = LKind::Command;
            up.cmd = kCmdBrowseUp;
            const size_t sl = launchBrowse_.find_last_of(L'\\');
            up.title = L"\u2191  " + (sl == std::wstring::npos ? launchBrowse_ : launchBrowse_.substr(sl + 1));
            up.sub = launchBrowse_;
            up.tag = L"Up";
            launchItems_.push_back(std::move(up));
        }
        struct BE { std::wstring name; bool dir; ULONGLONG t; ULONGLONG size; };
        std::vector<BE> all;
        WIN32_FIND_DATAW fd;
        HANDLE fh = FindFirstFileExW((launchBrowse_ + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (fh != INVALID_HANDLE_VALUE) {
            int seen = 0;
            do {
                const wchar_t* n = fd.cFileName;
                if (n[0] == L'.' && (!n[1] || (n[1] == L'.' && !n[2]))) continue;
                if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                if (!f.empty() && LowerW(n).find(f) == std::wstring::npos) continue;
                ULARGE_INTEGER u, sz;
                u.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                u.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                sz.LowPart = fd.nFileSizeLow;
                sz.HighPart = fd.nFileSizeHigh;
                all.push_back({n, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, u.QuadPart, sz.QuadPart});
            } while (FindNextFileW(fh, &fd) && ++seen < 5000);
            FindClose(fh);
        }
        std::sort(all.begin(), all.end(), [](const BE& a, const BE& b) {
            if (a.dir != b.dir) return a.dir;                              // folders first
            if (a.dir) return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;  // then A-Z
            return a.t > b.t;                                              // files: newest first
        });
        for (const BE& e : all) {
            if (launchItems_.size() >= 80) break;
            LItem it;
            it.kind = LKind::File;
            it.isDir = e.dir;
            it.title = e.name;
            it.target = launchBrowse_ + L"\\" + e.name;
            if (e.dir) it.sub = L"Enter opens   \u2192 goes in";
            else {
                FILETIME ft;
                ft.dwLowDateTime = (DWORD)(e.t & 0xFFFFFFFF);
                ft.dwHighDateTime = (DWORD)(e.t >> 32);
                FILETIME lt;
                SYSTEMTIME st{};
                FileTimeToLocalFileTime(&ft, &lt);
                FileTimeToSystemTime(&lt, &st);
                wchar_t b[64];
                const double mb = (double)e.size / 1048576.0;
                if (mb >= 1.0) swprintf_s(b, L"%04d-%02d-%02d   %.1f MB", st.wYear, st.wMonth, st.wDay, mb);
                else swprintf_s(b, L"%04d-%02d-%02d   %llu KB", st.wYear, st.wMonth, st.wDay, (e.size + 1023) / 1024);
                it.sub = b;
            }
            it.tag = e.dir ? L"Folder" : L"File";
            launchItems_.push_back(std::move(it));
        }
        if (launchItems_.size() == 1) {
            LItem it;
            it.kind = LKind::Calc;  // an inert row
            it.title = f.empty() ? L"This folder is empty" : L"Nothing here matches";
            it.sub = launchBrowse_;
            it.target = launchBrowse_;
            launchItems_.push_back(std::move(it));
        }
    } else if (empty) {
        for (const auto& t : cfg_.launcherPins) {  // pinned apps come first
            if (launchRecentN_ >= 6) break;
            LItem it;
            if (launcher_.AppFor(t, it)) { launchItems_.push_back(std::move(it)); ++launchRecentN_; }
        }
        for (const auto& t : cfg_.launcherRecent) {
            if (launchRecentN_ >= 6) break;
            if (std::find(cfg_.launcherPins.begin(), cfg_.launcherPins.end(), t) != cfg_.launcherPins.end()) continue;
            LItem it;
            if (launcher_.AppFor(t, it)) { launchItems_.push_back(std::move(it)); ++launchRecentN_; }
        }
        fileSearch_.Cancel();
    } else if (ContentQuery(editText_, nullptr)) {  // "c: words": the text INSIDE your files (Windows Search), asked for on purpose
        std::wstring cq;
        ContentQuery(editText_, &cq);
        if (cq.size() >= 2) {
            fileSearch_.Query(cq, true);
            if (fileHitsFor_ == L"\x01" + cq) {
                for (const FileHit& h : fileHits_) {
                    LItem it;
                    it.kind = LKind::File;
                    it.title = h.name;
                    std::wstring dir = h.path.substr(0, h.path.find_last_of(L'\\'));
                    if (dir.size() > 58) dir = L"..." + dir.substr(dir.size() - 55);
                    it.sub = dir;
                    it.target = h.path;
                    it.tag = L"Match inside";
                    launchItems_.push_back(std::move(it));
                }
            }
            if (launchItems_.empty()) {
                LItem it;
                it.kind = LKind::Calc;
                it.title = fileHitsFor_ == L"\x01" + cq ? L"Nothing found inside your files" : L"Searching inside files\u2026";
                it.sub = L"Only files Windows has indexed are searched";
                launchItems_.push_back(std::move(it));
            }
        } else {
            LItem it;
            it.kind = LKind::Calc;
            it.title = L"Type the words to find inside your files";
            it.sub = L"c: invoice total   (Windows Search, indexed folders only)";
            launchItems_.push_back(std::move(it));
            fileSearch_.Cancel();
        }
    } else if (ClipModeQuery(editText_)) {  // ">" : your copy history (type after it to filter), Enter pastes into the app you came from
        launchClipMode_ = true;
        fileSearch_.Cancel();
        std::wstring f = editText_.substr(editText_.find(L'>') + 1);
        while (!f.empty() && iswspace(f.front())) f.erase(f.begin());
        for (auto& c : f) c = (wchar_t)towlower(c);
        for (const ClipEntry& c : shelf_.Clips()) {
            if (launchItems_.size() >= 40) break;
            LItem it;
            it.kind = LKind::Clip;
            it.clipId = c.id;
            if (c.image) {
                if (!f.empty() && std::wstring(L"image").find(f) == std::wstring::npos) continue;
                it.title = L"Image  " + std::to_wstring(c.w) + L" \u00D7 " + std::to_wstring(c.h);
            } else {
                if (c.text.empty()) continue;
                if (!f.empty()) {
                    std::wstring l = c.text;
                    for (auto& ch : l) ch = (wchar_t)towlower(ch);
                    if (l.find(f) == std::wstring::npos) continue;
                }
                std::wstring one = c.text.substr(0, 110);
                for (auto& ch : one) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
                it.title = one;
            }
            it.sub = L"Enter to paste   Tab for more";
            launchItems_.push_back(std::move(it));
        }
    } else {
        LARGE_INTEGER t0, t1, fq;
        QueryPerformanceCounter(&t0);
        QueryPerformanceFrequency(&fq);
        LItem directItem;
        bool haveDirect = false, directOnly = false;
        {
            std::wstring url, path;
            const std::wstring t = TrimQuotes(editText_);
            if (LooksLikePath(t, path)) {
                haveDirect = directOnly = true;
                const DWORD at = GetFileAttributesW(path.c_str());
                directItem.kind = LKind::File;
                directItem.isDir = (at & FILE_ATTRIBUTE_DIRECTORY) != 0;
                directItem.title = path.substr(path.find_last_of(L'\\') == std::wstring::npos ? 0 : path.find_last_of(L'\\') + 1);
                if (directItem.title.empty()) directItem.title = path;
                directItem.sub = L"Open " + std::wstring(directItem.isDir ? L"folder" : L"file");
                directItem.target = path;
            } else if (LooksLikeUrl(t, url)) {
                haveDirect = true;
                directOnly = _wcsnicmp(t.c_str(), L"http", 4) == 0 || _wcsnicmp(t.c_str(), L"www.", 4) == 0;
                directItem.kind = LKind::Web;
                directItem.title = L"Open link";
                directItem.sub = url.size() > 70 ? url.substr(0, 67) + L"..." : url;
                directItem.target = url;
            }
        }
        const QFilter F = ParseFilters(editText_);
        const std::wstring qeff = F.active ? F.q : editText_;
        std::wstring ql = qeff;
        for (auto& c : ql) c = (wchar_t)towlower(c);
        bool handoffs = false;
        if (!directOnly && !F.active) {
            launcher_.Search(editText_, cfg_.launcherRecent, launchItems_);
            handoffs = true;
            if (!cfg_.launcherLearn.empty()) {  // what you did before with this text moves apps up
                for (LItem& it : launchItems_)
                    if (it.kind == LKind::App) it.score += LauncherLearnBoost(editText_, it.target);
            }
        }
        std::vector<LItem> extra;
        if (!directOnly && qeff.size() >= 2) {
            // files and folders from the name index + Windows Search (the answer arrives a moment later; the last one stays up meanwhile)
            fileSearch_.Query(qeff);
            if (!fileHitsFor_.empty() && qeff.compare(0, fileHitsFor_.size(), fileHitsFor_) == 0) {
                int nDir = 0, nFile = 0, topDirSc = 0;
                std::wstring topDir;
                std::vector<LItem> cand;
                for (const FileHit& h : fileHits_) {
                    if (!F.Allows(h)) continue;
                    bool dup = false;
                    for (const LItem& o : launchItems_) if (o.kind == LKind::File && _wcsicmp(o.target.c_str(), h.path.c_str()) == 0) dup = true;
                    if (dup) continue;
                    std::wstring low = h.name;
                    for (auto& c : low) c = (wchar_t)towlower(c);
                    std::wstring stem = low;
                    if (!h.isDir) { const size_t dot = stem.find_last_of(L'.'); if (dot != std::wstring::npos && dot > 0) stem.resize(dot); }
                    int sc = std::max(LauncherNameScore(stem, ql), LauncherNameScore(low, ql));
                    if (sc < 400) continue;  // loose or content-only matches are noise (a stray .h file for "choose a power plan")
                    int score = (h.isDir ? 1500 : 1000) + sc;
                    if (sc >= 1000) score = h.isDir ? 3600 : 3100;  // named exactly what you typed
                    std::wstring pl = h.path;
                    for (auto& c : pl) c = (wchar_t)towlower(c);
                    if (pl.find(L"\\downloads\\") != std::wstring::npos) {
                        const size_t dot = low.find_last_of(L'.');
                        const std::wstring ex = dot == std::wstring::npos ? L"" : low.substr(dot);
                        const bool junk = ex == L".exe" || ex == L".msi" || ex == L".zip" || ex == L".rar" || ex == L".7z" || ex == L".iso";
                        score -= junk ? 150 : 30;  // the Downloads pile is mostly leftovers
                    } else if (pl.find(L"\\desktop\\") != std::wstring::npos || pl.find(L"\\documents\\") != std::wstring::npos) {
                        score += 60;
                    }
                    const auto& rc = cfg_.launcherRecent;  // things you opened before rise
                    for (size_t r = 0; r < rc.size(); ++r)
                        if (_wcsicmp(rc[r].c_str(), h.path.c_str()) == 0) { score += 320 - (int)r * 10; break; }
                    LItem it;
                    it.kind = LKind::File;
                    it.isDir = h.isDir;
                    it.title = h.name;
                    std::wstring dir = h.path.substr(0, h.path.find_last_of(L'\\'));
                    if (dir.size() > 58) dir = L"..." + dir.substr(dir.size() - 55);
                    it.sub = dir;
                    it.target = h.path;
                    it.score = score;
                    cand.push_back(std::move(it));
                }
                std::stable_sort(cand.begin(), cand.end(), [](const LItem& a, const LItem& b) { return a.score > b.score; });
                for (LItem& it : cand) {
                    if (it.isDir) { if (nDir >= 3) continue; ++nDir; }
                    else { if (nFile >= 4) continue; ++nFile; }
                    if (it.isDir && it.score > topDirSc) { topDirSc = it.score; topDir = it.target; }
                    extra.push_back(std::move(it));
                }
                if (topDirSc >= 3000) {  // a folder named just like that: its newest files come next
                    int k = 0;
                    for (const FolderFile& f : RecentFilesIn(topDir, 3)) {
                        bool dup = false;
                        for (const LItem& o : extra) if (_wcsicmp(o.target.c_str(), f.path.c_str()) == 0) dup = true;
                        if (dup) continue;
                        LItem it;
                        it.kind = LKind::File;
                        it.title = f.name;
                        it.sub = L"In " + topDir.substr(topDir.find_last_of(L'\\') + 1);
                        it.target = f.path;
                        it.score = topDirSc - 40 - k * 5;
                        extra.push_back(std::move(it));
                        ++k;
                    }
                }
            }
        }
        if (!directOnly && !F.active && qeff.size() >= 3 && !haveDirect) {  // on request only: look inside the files
            LItem it;
            it.kind = LKind::Command;
            it.cmd = kCmdContentSearch;
            it.title = L"Search inside files for \u201C" + qeff + L"\u201D";
            it.sub = L"Enter looks at the text in your documents";
            it.target = qeff;
            it.tag = L"Content";
            it.score = 1;
            extra.push_back(std::move(it));
        }
        if (haveDirect) { directItem.score = 9000; extra.push_back(std::move(directItem)); }
        const size_t at = handoffs && launchItems_.size() >= 2 ? launchItems_.size() - 2 : launchItems_.size();  // above the two hand-offs at the bottom
        launchItems_.insert(launchItems_.begin() + (long)at, extra.begin(), extra.end());
        const size_t n = handoffs && launchItems_.size() >= 2 ? launchItems_.size() - 2 : launchItems_.size();
        std::stable_sort(launchItems_.begin(), launchItems_.begin() + (long)n, [](const LItem& a, const LItem& b) { return a.score > b.score; });
        for (LItem& it : launchItems_) {  // the small label on every row
            switch (it.kind) {
                case LKind::App: it.tag = L"App"; break;
                case LKind::File: it.tag = it.isDir ? L"Folder" : L"File"; break;
                case LKind::Web: it.tag = it.title.compare(0, 6, L"Search") == 0 ? L"" : L"Web"; break;
                case LKind::Command:
                    it.tag = it.cmd == kCmdSetting ? (it.target.compare(0, 12, L"ms-settings:") == 0 ? L"Setting" : L"Control Panel") : L"Command";
                    break;
                case LKind::Power: it.tag = L"Command"; break;
                default: break;
            }
        }
        QueryPerformanceCounter(&t1);
        launchMs_ = (float)((double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)fq.QuadPart);
    }
    launchRows_.clear();
    for (size_t i = 0; i < launchItems_.size(); ++i) {
        const LItem& it = launchItems_[i];
        LaunchRow r;
        r.title = it.title;
        r.sub = it.sub;
        r.tag = it.tag;
        r.kind = (int)it.kind;
        r.cmd = it.cmd;
        r.section = 0;
        if (it.kind == LKind::App) FillIcon(it.target, r.icon);
        else if (it.kind == LKind::File) FillIcon(L"T|" + it.target, r.icon);  // a preview of the file (loads in the background)
        launchRows_.push_back(std::move(r));
    }
    if (empty != launchEmptyPrev_) { launchPopT_ = NowSec(); launchEmptyPrev_ = empty; }  // rows ease in again only when the view changes
    if (resetSel) { launchSel_ = 0.f; launchTop_ = 0; }
    else if (!keepKey.empty()) {
        for (size_t i = 0; i < launchItems_.size(); ++i) {
            const LItem& li = launchItems_[i];
            if (li.target + L"\x1f" + li.title + L"\x1f" + std::to_wstring((int)li.kind) == keepKey) {
                launchSel_ = (float)i;
                launchTop_ = (int)i - keepOff;
                break;
            }
        }
    }
    launchSel_ = std::clamp(launchSel_, 0.f, (float)std::max<int>((int)launchRows_.size() - 1, 0));
    if (resetSel) launchAct_ = 0;
    LauncherActHint();
    launchTop_ = std::clamp(launchTop_, 0, std::max(0, (int)launchRows_.size() - kLnRowsVis));
    if (launchOpen_) Retarget();  // the pill grows or shrinks to the list
    StartAnim();
    Invalidate();
}

bool NotchWindow::LauncherKey(WPARAM vk) {
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0, ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const int n = (int)launchRows_.size(), cur = (int)std::lround(launchSel_);
    const bool empty = editText_.empty();
    auto edited = [&] { launchConfirm_ = -1; LauncherQuery(); Invalidate(); };
    auto browseUp = [&] { LauncherBrowseUp(); Invalidate(); };
    auto browseIn = [&] {
        if (cur >= 0 && cur < (int)launchItems_.size() && launchItems_[(size_t)cur].kind == LKind::File && launchItems_[(size_t)cur].isDir) {
            launchBrowse_ = launchItems_[(size_t)cur].target;
            editText_.clear();
            editCaret_ = 0;
            edited();
        }
    };
    auto sp = [&](size_t i) { return iswspace(editText_[i]) != 0; };
    switch (vk) {
        case VK_RETURN:
            if (launchAct_ > 0) {  // an action chosen with Tab
                const auto acts = LauncherActions(cur);
                if (launchAct_ <= (int)acts.size()) { const int id = acts[(size_t)launchAct_ - 1].first; launchAct_ = 0; LauncherAction(cur, id); return true; }
            }
            if (shift && LauncherAddToShelf(cur)) return true;  // Shift+Enter: put the file on the shelf instead of opening it
            LauncherRun(cur, ctrl, shift);                      // ...and on an app it means "a new window"

            return true;
        case VK_ESCAPE:
            if (!launchBrowse_.empty()) { launchBrowse_.clear(); editText_.clear(); editCaret_ = 0; edited(); }  // out of the folder
            else if (!empty) { editText_.clear(); editCaret_ = 0; edited(); }
            else CloseLauncher(false);
            return true;
        case VK_DOWN: if (!LauncherEmptyView()) LauncherSelect(cur + 1); return true;
        case VK_UP: if (!LauncherEmptyView()) LauncherSelect(cur - 1); return true;
        case VK_NEXT: if (!LauncherEmptyView()) LauncherSelect(cur + kLnRowsVis); return true;
        case VK_PRIOR: if (!LauncherEmptyView()) LauncherSelect(cur - kLnRowsVis); return true;
        case VK_TAB: {  // quick actions of the selected row; a row with none just moves the selection
            const auto acts = LauncherActions(cur);
            if (acts.empty()) { LauncherSelect(cur + (shift ? -1 : 1)); return true; }
            const int m = (int)acts.size() + 1;
            launchAct_ = (launchAct_ + (shift ? m - 1 : 1)) % m;
            LauncherActHint();
            Invalidate();
            return true;
        }
        case VK_BACK:
            if (!launchBrowse_.empty() && empty) { browseUp(); return true; }
            if (ctrl) {  // Ctrl+Backspace: the word before the caret
                int c = std::clamp(editCaret_, 0, (int)editText_.size());
                const int end = c;
                while (c > 0 && sp((size_t)c - 1)) --c;
                while (c > 0 && !sp((size_t)c - 1)) --c;
                editText_.erase((size_t)c, (size_t)(end - c));
                editCaret_ = c;
                edited();
                return true;
            }
            return false;
        case VK_DELETE:
            if (ctrl) {  // Ctrl+Delete: the word after the caret
                int c = std::clamp(editCaret_, 0, (int)editText_.size());
                int e = c;
                while (e < (int)editText_.size() && sp((size_t)e)) ++e;
                while (e < (int)editText_.size() && !sp((size_t)e)) ++e;
                editText_.erase((size_t)c, (size_t)(e - c));
                edited();
                return true;
            }
            return false;
        case VK_LEFT:
            if (!launchBrowse_.empty() && empty) { browseUp(); return true; }
            if (empty) { LauncherSelect(cur - 1); return true; }
            if (ctrl) {
                int c = std::clamp(editCaret_, 0, (int)editText_.size());
                while (c > 0 && sp((size_t)c - 1)) --c;
                while (c > 0 && !sp((size_t)c - 1)) --c;
                editCaret_ = c;
                Invalidate();
                return true;
            }
            return false;
        case VK_RIGHT:
            if (!launchBrowse_.empty() && empty) { browseIn(); return true; }
            if (empty) { LauncherSelect(cur + 1); return true; }
            if (ctrl) {
                int c = std::clamp(editCaret_, 0, (int)editText_.size());
                while (c < (int)editText_.size() && sp((size_t)c)) ++c;
                while (c < (int)editText_.size() && !sp((size_t)c)) ++c;
                editCaret_ = c;
                Invalidate();
                return true;
            }
            return false;
        default: (void)n; return false;
    }
}

int NotchWindow::LauncherHit(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const float w = sw_.x, h = sh_.x;
    const int n = (int)launchRows_.size();
    if (n == 0) return -1;
    if (editText_.empty()) {
        for (int i = 0; i < n; ++i) {
            const float tx = LnTileX(w, i, n);
            if (xl >= tx && xl <= tx + kLnTileW && yl >= kLnTileY0 && yl <= kLnTileY0 + kLnTileH) return i;
        }
        return -1;
    }
    if (yl < kLnRowY0 || yl > h - 6.f || xl < 10.f || xl > w - 10.f) return -1;
    const int i = (int)std::floor((yl - kLnRowY0) / kLnRowH + launchScrollPos_);
    return i >= 0 && i < n ? i : -1;
}

bool NotchWindow::LauncherDoorHit(int x, int y) const {
    if (!expanded_ || notifOpen_ || clipOpen_ || editMode_ || launchOpen_ || dormant_ || sop_.x < 0.5f || sh_.x < 100.f) return false;
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    return xl >= 3.f && xl <= 31.f && yl >= 3.f && yl <= 29.f;
}

// Sleep needs the shutdown privilege; rundll32 alone often hibernates or does nothing.
static void DoSleep() {
    HANDLE tok = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
        CloseHandle(tok);
    }
    using SetSuspendStateFn = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);
    bool ok = false;
    if (HMODULE m = LoadLibraryW(L"powrprof.dll")) {
        if (auto fn = reinterpret_cast<SetSuspendStateFn>(GetProcAddress(m, "SetSuspendState"))) ok = fn(FALSE, TRUE, FALSE) != 0;
        FreeLibrary(m);
    }
    if (!ok) ShellExecuteW(nullptr, L"open", L"rundll32.exe", L"powrprof.dll,SetSuspendState 0,1,0", nullptr, SW_HIDE);
}

// Puts a file result on the shelf (a shortcut from Recent is followed to the real file). The row says so for a moment.
bool NotchWindow::LauncherAddToShelf(int idx) {
    if (idx < 0 || idx >= (int)launchItems_.size() || idx >= (int)launchRows_.size()) return false;
    const LItem& it = launchItems_[(size_t)idx];
    if (it.kind != LKind::File || it.target.empty()) return false;
    const std::wstring real = ResolveShortcut(it.target);
    if (GetFileAttributesW(real.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    std::vector<std::wstring> paths{real};
    shelf_.Add(std::move(paths));
    launchRows_[(size_t)idx].sub = L"Added to the shelf";
    StartAnim();
    Invalidate();
    return true;
}

// Right-click on a launcher row.
// The row's quick actions (Tab cycles them, the right-click menu lists them). id, label.
std::vector<std::pair<int, std::wstring>> NotchWindow::LauncherActions(int idx) const {
    std::vector<std::pair<int, std::wstring>> a;
    if (idx < 0 || idx >= (int)launchItems_.size()) return a;
    const LItem& it = launchItems_[(size_t)idx];
    if (it.kind == LKind::App) {
        a.push_back({6, L"Open new window"});
        a.push_back({2, L"Run as administrator"});
        const auto& pn = cfg_.launcherPins;
        a.push_back(std::find(pn.begin(), pn.end(), it.target) != pn.end() ? std::make_pair(10, std::wstring(L"Unpin")) : std::make_pair(9, std::wstring(L"Pin to start")));
    } else if (it.kind == LKind::File && !it.target.empty()) {
        if (it.isDir) a.push_back({11, L"Browse folder"});
        a.push_back({3, L"Add to shelf"});
        if (!it.isDir) {
            bool toPdf = false, toDocx = false, toJpg = false;
            ConvertOptions(ResolveShortcut(it.target), toPdf, toDocx, toJpg);
            if (toPdf) a.push_back({12, L"Convert to PDF"});
            if (toDocx) a.push_back({13, L"Convert to Word"});
            if (toJpg) a.push_back({14, L"Convert to JPG"});
        }
        a.push_back({4, L"Show in folder"});
        a.push_back({5, L"Copy path"});
    }
    else if (it.kind == LKind::Clip) a.push_back(launchClipMode_ ? std::make_pair(7, std::wstring(L"Copy only")) : std::make_pair(8, std::wstring(L"Paste")));
    return a;
}

// Puts the Tab hint (or the chosen action) on the selected row only.
void NotchWindow::LauncherActHint() {
    const int cur = (int)std::lround(launchSel_);
    for (auto& r : launchRows_) { r.act.clear(); r.actOn = false; }
    if (launchAct_ < 0) launchAct_ = 0;
    if (cur < 0 || cur >= (int)launchRows_.size()) return;
    const auto acts = LauncherActions(cur);
    if (acts.empty()) { launchAct_ = 0; return; }
    if (launchAct_ > (int)acts.size()) launchAct_ = 0;
    launchRows_[(size_t)cur].act = launchAct_ > 0 ? L"\u21E5  " + acts[(size_t)launchAct_ - 1].second + L"  \u21B5" : L"Tab  actions";
    launchRows_[(size_t)cur].actOn = launchAct_ > 0;
}

void NotchWindow::LauncherAction(int idx, int id) {
    if (idx < 0 || idx >= (int)launchItems_.size()) return;
    const LItem it = launchItems_[(size_t)idx];
    switch (id) {
        case 1: LauncherRun(idx, false); break;
        case 2: LauncherRun(idx, true); break;
        case 6: LauncherRun(idx, false, true); break;
        case 3: LauncherAddToShelf(idx); break;
        case 4: {
            const std::wstring real = ResolveShortcut(it.target);
            ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + real + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            CloseLauncher(true);
            break;
        }
        case 5: shelf_.SetClipboardText(ResolveShortcut(it.target)); break;
        case 12:
        case 13:
        case 14:
            ShowToast(id == 12 ? L"Converting to PDF\u2026" : id == 13 ? L"Converting to Word\u2026" : L"Converting to JPG\u2026", IconKind::Tray, false, 2.5f);
            ConvertAsync(hwnd_, WM_CONVERT, ResolveShortcut(it.target), id == 12 ? ConvTarget::Pdf : id == 13 ? ConvTarget::Docx : ConvTarget::Jpg);
            break;
        case 9:
        case 10: {  // pin / unpin an app on the launcher's start view
            auto& pn = cfg_.launcherPins;
            pn.erase(std::remove(pn.begin(), pn.end(), it.target), pn.end());
            if (id == 9) { pn.insert(pn.begin(), it.target); if (pn.size() > 6) pn.resize(6); }
            cfg_.Save();
            LauncherQuery(false);
            break;
        }
        case 11:
            launchBrowse_ = it.target;
            editText_.clear();
            editCaret_ = 0;
            LauncherQuery();
            break;
        case 7: launchCopyOnly_ = true; LauncherRun(idx, false); launchCopyOnly_ = false; break;
        case 8: launchPasteNext_ = true; LauncherRun(idx, false); launchPasteNext_ = false; break;
        default: break;
    }
}

void NotchWindow::LauncherRowMenu(int idx) {
    if (idx < 0 || idx >= (int)launchItems_.size()) return;
    LauncherSelect(idx);
    std::vector<MenuEntry> m = {{1, L"Open", false, true, false}};
    const auto acts = LauncherActions(idx);
    if (!acts.empty()) m.push_back({0, L"", false, true, true});
    for (const auto& a : acts) m.push_back({(UINT)a.first, a.second, false, true, false});
    const UINT id = RunMenu(m);
    if (!launchOpen_) return;
    LauncherAction(idx, (int)id);
}

static std::wstring AppKey(const std::wstring& app) {
    std::wstring k = app;
    for (auto& c : k) c = (wchar_t)towlower(c);
    return k;
}

// Right-click on a notification row: how this app's notifications behave from now on (saved as a rule in config.json).
void NotchWindow::ShowNotifMenu(int idx) {
    if (idx < 0 || idx >= (int)notifs_.size()) return;
    const std::wstring app = notifs_[(size_t)idx].app;
    const std::wstring key = AppKey(app);
    int cur = 0;  // 0 show, 1 bell only, 2 mute, 3 quiet for a while
    long long until = 0;
    for (const auto& r : cfg_.notifRules) {
        const size_t eq = r.rfind(L'=');
        if (eq == std::wstring::npos || r.compare(0, eq, key) != 0) continue;
        std::wstring v = r.substr(eq + 1);
        const size_t at = v.find(L'@');
        if (at != std::wstring::npos) {
            until = wcstoll(v.c_str() + at + 1, nullptr, 10);
            if ((long long)time(nullptr) >= until) { cur = 0; continue; }
            cur = 3;
            continue;
        }
        cur = v == L"mute" ? 2 : v == L"bell" ? 1 : 0;
    }
    const long long now = (long long)time(nullptr);
    const int pv = PreviewModeFor(app);
    bool pvOwn = false;
    for (const auto& r : cfg_.notifRules) {
        const size_t eq = r.rfind(L'=');
        if (eq != std::wstring::npos && r.compare(0, eq, key + L"#preview") == 0) pvOwn = true;
    }
    std::vector<MenuEntry> m = {{1, L"Show banners for " + app, cur == 0, true, false},
                                {2, L"Bell only for " + app + L" (no banner)", cur == 1, true, false},
                                {5, L"Quiet for 1 hour", cur == 3 && until - now <= 3700, true, false},
                                {6, L"Quiet until tomorrow", cur == 3 && until - now > 3700, true, false},
                                {3, L"Mute " + app, cur == 2, true, false},
                                {0, L"", false, true, true},
                                {10, L"Banner shows sender and message", pv == 0, true, false},
                                {11, L"Banner shows the sender only", pv == 1, true, false},
                                {12, L"Banner shows just the logo", pv == 2, true, false},
                                {13, L"Banner text: use the default", !pvOwn, true, false},
                                {0, L"", false, true, true},
                                {7, L"Clear all from " + app, false, true, false},
                                {4, L"Remove this notification", false, true, false}};
    const UINT id = RunMenu(m);
    if ((id >= 1 && id <= 3) || id == 5 || id == 6) {
        auto& rules = cfg_.notifRules;
        rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const std::wstring& r) {
            const size_t eq = r.rfind(L'=');
            return eq != std::wstring::npos && r.compare(0, eq, key) == 0;
        }), rules.end());
        std::wstring toast;
        if (id == 2) { rules.push_back(key + L"=bell"); toast = L"Bell only for " + app; }
        else if (id == 3) { rules.push_back(key + L"=mute"); toast = L"Muted " + app; }
        else if (id == 5) { rules.push_back(key + L"=bell@" + std::to_wstring(now + 3600)); toast = app + L" quiet for 1 hour"; }
        else if (id == 6) {
            time_t t = time(nullptr);
            tm lt{};
            localtime_s(&lt, &t);
            if (lt.tm_hour >= 8) lt.tm_mday += 1;
            lt.tm_hour = 8; lt.tm_min = 0; lt.tm_sec = 0; lt.tm_isdst = -1;
            rules.push_back(key + L"=bell@" + std::to_wstring((long long)mktime(&lt)));
            toast = app + L" quiet until tomorrow";
        } else toast = L"Banners on for " + app;
        cfg_.Save();
        ShowToast(toast, IconKind::Bell, false, 1.6f);
    } else if (id >= 10 && id <= 13) {
        auto& rules = cfg_.notifRules;
        const std::wstring pk = key + L"#preview";
        rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const std::wstring& r) {
            const size_t eq = r.rfind(L'=');
            return eq != std::wstring::npos && r.compare(0, eq, pk) == 0;
        }), rules.end());
        if (id != 13) rules.push_back(pk + L"=" + std::to_wstring(id - 10));
        cfg_.Save();
        ShowToast(id == 13 ? L"Banner text: default for " + app : L"Banner text changed for " + app, IconKind::Bell, false, 1.8f);
        Retarget();
    } else if (id == 7) {
        DismissApp(app);
    } else if (id == 4 && idx < (int)notifs_.size()) {
        DismissNotif((size_t)idx);
    }
    ArmHoverIfOver();
}

void NotchWindow::LauncherBrowseUp() {  // one folder up; out of browsing at the top of a drive
    const size_t sl = launchBrowse_.find_last_of(L'\\');
    if (sl == std::wstring::npos || sl < 3) launchBrowse_.clear();
    else launchBrowse_.resize(sl);
    editText_.clear();
    editCaret_ = 0;
    launchConfirm_ = -1;
    LauncherQuery();
}

void NotchWindow::LauncherRun(int idx, bool admin, bool newWindow) {
    if (idx < 0 || idx >= (int)launchItems_.size()) return;
    const LItem it = launchItems_[(size_t)idx];
    if (it.cmd == kCmdBrowseUp) { LauncherBrowseUp(); return; }  // stays open
    if (it.kind == LKind::Calc && !launchBrowse_.empty()) return;  // the "empty folder" note
    if (it.confirm) {  // restart / shut down / sign out: a second Enter within 3 s
        const double now = NowSec();
        if (launchConfirm_ != idx || now - launchConfirmT_ > 3.0) {
            launchConfirm_ = idx;
            launchConfirmT_ = now;
            SetTimer(hwnd_, IDT_LAUNCHCONF, 3100, nullptr);
            StartAnim();
            Invalidate();
            return;
        }
    }
    launchConfirm_ = -1;
    bool opened = false;  // something else is taking the foreground: do not hand it back to the old window
    switch (it.kind) {
        case LKind::App: {
            LauncherLearn(editText_, it.target);
            auto& rc = cfg_.launcherRecent;
            rc.erase(std::remove(rc.begin(), rc.end(), it.target), rc.end());
            rc.insert(rc.begin(), it.target);
            if (rc.size() > 12) rc.resize(12);
            cfg_.Save();
            if (admin) ShellExecuteW(hwnd_, L"runas", it.target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            else ActivateApp(it.target, newWindow);
            opened = true;
            break;
        }
        case LKind::File:
        case LKind::Web:
        case LKind::FileSearch:
            if (it.kind == LKind::File) {  // remembered: things you open rise next time
                auto& rc = cfg_.launcherRecent;
                rc.erase(std::remove(rc.begin(), rc.end(), it.target), rc.end());
                rc.insert(rc.begin(), it.target);
                if (rc.size() > 30) rc.resize(30);
                cfg_.Save();
            }
            ShellExecuteW(hwnd_, L"open", it.target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            opened = true;
            break;
        case LKind::Calc:
            if (OpenClipboard(hwnd_)) {
                EmptyClipboard();
                const size_t bytes = (it.target.size() + 1) * sizeof(wchar_t);
                if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                    if (void* p = GlobalLock(g)) { memcpy(p, it.target.c_str(), bytes); GlobalUnlock(g); }
                    if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
                }
                CloseClipboard();
            }
            break;
        case LKind::Clip: {
            const auto& clips = shelf_.Clips();
            for (size_t i = 0; i < clips.size(); ++i)
                if (clips[i].id == it.clipId) { shelf_.CopyClip(i); break; }
            // from ">" (or the Paste action) it goes straight into the app you came from
            if ((launchClipMode_ || launchPasteNext_) && !launchCopyOnly_ && prevFg_ && IsWindow(prevFg_)) pastePending_ = true;
            break;
        }
        case LKind::Command:
        case LKind::Power:
            LauncherCommand(it);
            if (it.cmd == kCmdCalc) opened = true;
            break;
    }
    if (opened) prevFg_ = nullptr;
    CloseLauncher(true);
    if (pastePending_) SetTimer(hwnd_, IDT_PASTE, 180, nullptr);  // once focus is back in that app
}

void NotchWindow::LauncherCommand(const LItem& it) {
    auto run = [&](const wchar_t* exe, const wchar_t* args) { ShellExecuteW(nullptr, L"open", exe, args, nullptr, SW_HIDE); };
    switch (it.cmd) {
        case kCmdPlayPause: media_.PlayPause(); break;
        case kCmdNext: media_.Next(); break;
        case kCmdPrev: media_.Prev(); break;
        case kCmdMuteApp:
            if (MediaActive()) { RefreshVolume(); ToggleMute(); }
            break;
        case kCmdMuteMic: MicToggleMute(); PollMic(); break;
        case kCmdDnd:
            if (userDnd_) { ClearDnd(); ShowToast(L"Do Not Disturb off", IconKind::Bell, false, 1.6f); }
            else { SetDnd(0); ShowToast(L"Do Not Disturb on", IconKind::Bell, false, 1.6f); }
            break;
        case kCmdLyrics:
            ToggleLyrics();
            ShowToast(lyricsOn_ ? L"Lyrics on" : L"Lyrics off", IconKind::Lyrics, false, 1.4f);
            break;
        case kCmdHide: launchRestoreHidden_ = false; SetUserHidden(true); break;
        case kCmdTimer:
            if (tmAlert_) TmDismiss();
            SetTmMode(0);
            if (tmRunning_) TmToggle();
            tmSavedTimerMs_ = tmTotalMs_ = tmRemainMs_ = (int64_t)it.num;
            tmStarted_ = false;
            TmToggle();
            break;
        case kCmdStopwatch:
            if (tmAlert_) TmDismiss();
            SetTmMode(1);
            TmReset();
            TmToggle();
            break;
        case kCmdFocus:
            if (tmAlert_) TmDismiss();
            SetTmMode(2);
            TmReset();
            TmToggle();
            break;
        case kCmdVolume:
            if (MediaActive()) { volume_ = (float)it.num; AppVolumeSet(mi_.srcApp, volume_); Invalidate(); }
            break;
        case kCmdCalc: ShellExecuteW(nullptr, L"open", L"calc.exe", nullptr, nullptr, SW_SHOWNORMAL); break;
        case kCmdContentSearch:  // stays open: the box becomes "c: words"
            editText_ = L"c: " + it.target;
            editCaret_ = (int)editText_.size();
            LauncherQuery();
            return;
        case kCmdCurrency:
            ShowToast(L"Getting the rate\u2026", IconKind::Clock, false, 2.f);
            CurrencyAsync(hwnd_, WM_CURRENCY, it.target);
            break;
        case kCmdSetting: {
            const std::wstring& t = it.target;
            const bool cpl = t.size() > 4 && _wcsicmp(t.c_str() + t.size() - 4, L".cpl") == 0;
            if (cpl) {  // Control Panel items are opened by control.exe (a bare .cpl is not reliably launchable)
                const HINSTANCE r = ShellExecuteW(nullptr, L"open", L"control.exe", t.c_str(), nullptr, SW_SHOWNORMAL);
                if ((INT_PTR)r <= 32) ShellExecuteW(nullptr, L"open", L"rundll32.exe", (L"shell32.dll,Control_RunDLL " + t).c_str(), nullptr, SW_SHOWNORMAL);
            } else {
                const HINSTANCE r = ShellExecuteW(nullptr, L"open", t.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                if ((INT_PTR)r <= 32 && t.compare(0, 12, L"ms-settings:") != 0)  // a tool that failed to start: try it through cmd
                    ShellExecuteW(nullptr, L"open", L"cmd.exe", (L"/c start \"\" \"" + t + L"\"").c_str(), nullptr, SW_HIDE);
            }
            break;
        }
        case kCmdRadioWifi: RadioAsync(hwnd_, WM_RADIO, kRadioToggleWifi); break;
        case kCmdRadioBt: RadioAsync(hwnd_, WM_RADIO, kRadioToggleBt); break;
        case kCmdLock: LockWorkStation(); break;
        case kCmdSleep: DoSleep(); break;
        case kCmdRestart: run(L"shutdown.exe", L"/r /t 0"); break;
        case kCmdShutdown: run(L"shutdown.exe", L"/s /t 0"); break;
        case kCmdSignOut: run(L"shutdown.exe", L"/l"); break;
        default: break;
    }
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
    if (mode == 4) { launchOpen_ = false; launchConfirm_ = -1; fileSearch_.Cancel(); }  // the launcher folds away (its rows linger until the fade ends)
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_NOACTIVATE);
    if (commit) {
        if (mode == 3) {
            TmCommitEdit();
        } else if (mode == 1) {
            shelf_.StartZip(editText_, SelectedIds());  // selected files only; nothing selected = every file
            sel_.clear();
        } else {
            const int i = shelf_.IndexOfId(editItemId_);
            if (i >= 0) shelf_.RenameZip((size_t)i, editText_);
        }
    }
    if (prevFg_ && IsWindow(prevFg_)) SetForegroundWindow(prevFg_);  // give focus back to the user's app
    prevFg_ = nullptr;
    if (mode == 4) {
        const bool col = launchCollapseOnClose_;
        launchCollapseOnClose_ = false;
        if (launchRestoreHidden_) { launchRestoreHidden_ = false; SetUserHidden(true); }          // it was hidden: grow, then tuck away again
        else if (col || launchFromCollapsed_ || !CursorOverPill()) Collapse();                    // back to the idle notch, not to a slide
        Retarget();
        StartAnim();
    } else if (expanded_ && !CursorOverPill()) ArmCollapse();
    Invalidate();
}

void NotchWindow::OnChar(wchar_t ch) {
    if (editMode_ == 3) {  // digits only, shifted in from the right, at most six
        if (ch >= L'0' && ch <= L'9') {
            if (editSelAll_) { editText_.clear(); editSelAll_ = false; }
            if (editText_.size() < 6 && !(editText_.empty() && ch == L'0')) editText_.push_back(ch);
            Invalidate();
        }
        return;
    }
    if (editMode_ == 4) {
        if (ch >= 32 && ch != 127 && editText_.size() < 80) {
            editText_.insert((size_t)std::clamp(editCaret_, 0, (int)editText_.size()), 1, ch);
            ++editCaret_;
            launchConfirm_ = -1;
            LauncherQuery();
            Invalidate();
        }
        return;
    }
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
    if (editMode_ == 4 && LauncherKey(vk)) return;
    if (editMode_ == 3) {
        if (vk == VK_RETURN) EndEdit(true);
        else if (vk == VK_ESCAPE) EndEdit(false);
        else if (vk == VK_BACK) { if (editSelAll_) editText_.clear(); else if (!editText_.empty()) editText_.pop_back(); editSelAll_ = false; Invalidate(); }
        return;
    }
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
                                if (t[k] < 32 || (editMode_ != 4 && wcschr(L"\\/:*?\"<>|", t[k]))) continue;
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
    if (editMode_ == 4) { launchConfirm_ = -1; LauncherQuery(); }
    Invalidate();
}

void NotchWindow::OnShelfChanged(bool added) {
    PruneSelection();
    ClampScroll();
    ClampClip();
    Retarget();
    if (added) {  // a zip finished or a screenshot was staged: show it
        CloseClipPanel();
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

    if (clipOpen_) {  // the clipboard panel: vertical scrolls it, a horizontal swipe closes it and is used up
        if (!horizontal) {
            const float mx = ClipMaxPx();
            clipPosT_ = std::clamp(clipPosT_ + (pad ? units * kPadPx : units / (float)WHEEL_DELTA * 42.f), 0.f, mx);
            scrollInputT_ = now;
            ClearHover();
            StartAnim();
            return;
        }
        if (gMode_ == 2) return;
        gAccum_ += units;
        if (!pad || std::fabs(gAccum_) >= kSwipeMin) {
            gMode_ = 2;
            gSign_ = sgn;
            CloseClipPanel();
            StartAnim();
        }
        return;
    }

    // the shelf scrolls only while the pointer is over it; anywhere else the wheel / swipe navigates as usual
    bool overShelf = false;
    if (InputDockReady() && view_ == 2) {
        POINT cp;
        float cxl = 0.f, cyl = 0.f;
        if (GetCursorPos(&cp)) {
            ScreenToClient(hwnd_, &cp);
            ToPillLocal(cp.x, cp.y, cxl, cyl);
            const DeckRegions R = Deck(sw_.x, 2.f);
            overShelf = cxl >= R.split && cyl >= 26.f && cyl <= 132.f;
        }
    }
    const bool shelfScrollable = overShelf && ShelfMaxPx(2) > 0.5f;
    auto scrollShelf = [&](float px) {
        shelfPosT_ = std::clamp(shelfPosT_ + px, 0.f, ShelfMaxPx(2));
        scrollInputT_ = now;
        scrollSnapPending_ = true;
        ClearHover();
        StartAnim();
    };
    if (!horizontal) {
        if (pad) {  // a vertical touchpad swipe only scrolls a long list; it never changes slide
            if (shelfScrollable) scrollShelf(units * kPadPx);
            return;
        }
        if (shelfScrollable) {  // mouse wheel on a long shelf: one tile per notch; the start edge moves back to the Split
            const bool atStart = units < 0.f && shelfPosT_ <= 0.5f;
            const bool atEnd = units > 0.f && shelfPosT_ >= ShelfMaxPx(2) - 0.5f;
            if (!atStart && !atEnd) { scrollShelf(units / (float)WHEEL_DELTA * 79.f); return; }
            if (atEnd || now - scrollInputT_ < 0.35f) return;  // at either edge: not a navigation, unless the wheel keeps going
        }
    }

    if (gMode_ == 2) return;  // this gesture already made its step
    gSign_ = sgn;
    gAccum_ += units;
    // a notch is exact (one event, one step); a touchpad has to travel a real distance
    const float need = pad ? kSwipeMin : 0.f;
    if (pad && std::fabs(gAccum_) < need) return;
    gMode_ = 2;
    gSpeed_ = std::fabs(gAccum_) / std::max(now - gT0_, 0.016f);
    if (lastStepT_ >= 0.f && now - lastStepT_ < kStepCooldown) return;
    lastStepT_ = now;
    Navigate(gAccum_ > 0.f ? 1 : -1);
    StartAnim();
}

UINT NotchWindow::RunMenu(const std::vector<MenuEntry>& entries) {
    std::vector<PopupItem> items;
    for (const MenuEntry& e : entries) items.push_back({e.id, e.text, e.checked, e.enabled, e.sep});
    POINT p;
    GetCursorPos(&p);
    menuOpen_ = true;
    KillTimer(hwnd_, IDT_HOVER_OUT);
    const UINT id = ShowPopupMenu(hwnd_, p, items, dpi_ / 96.f);  // our own black popup: never takes focus, so nothing to give back
    menuOpen_ = false;
    if (expanded_ && !CursorOverPill()) ArmCollapse();  // the pointer may have wandered off while the menu was open
    return id;
}

// ---- clock, tray icon, hide, Do Not Disturb timers ------------------------------------------------
void NotchWindow::UpdateClock(bool animate) {
    if (!hwnd_) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t b[8];
    int hr = st.wHour;
    if (!cfg_.clock24h) hr = hr % 12 == 0 ? 12 : hr % 12;
    swprintf_s(b, cfg_.clock24h ? L"%02d:%02d" : L"%d:%02d", hr, st.wMinute);
    {   // the home view's date line ("Sunday, 22 November 2026"), only rebuilt when the day changes
        wchar_t d[64] = {};
        if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &st, nullptr, d, 64, nullptr) > 0 && dateText_ != d) {
            dateText_ = d;
            Invalidate();
        }
    }
    if (clockText_ != b) {
        clockPrev_ = clockText_;
        clockText_ = b;
        if (animate && !clockPrev_.empty() && clockPrev_.size() == clockText_.size()) {
            clockT0_ = NowSec();
            if (!dormant_) StartAnim();
        } else {
            clockT0_ = -10.f;
        }
        Invalidate();
    }
    // one timer, aimed at the next minute: no polling, no wake-ups in between
    KillTimer(hwnd_, IDT_CLOCK);
    if ((cfg_.idleClock || expanded_) && !dormant_) {
        const UINT ms = (UINT)((60 - st.wSecond) * 1000 - st.wMilliseconds) + 20;
        SetTimer(hwnd_, IDT_CLOCK, ms, nullptr);
    }
}

bool NotchWindow::ClockBusy() const { return (cfg_.idleClock || expanded_) && NowSec() - clockT0_ < kRollSec + 0.05f; }

namespace {
// A small pill glyph for the tray: black body, white outline, anti-aliased, works on light and dark taskbars.
HICON MakeTrayIcon(int px) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = px;
    bi.bmiHeader.biHeight = -px;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP color = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color || !bits) return nullptr;
    auto* p = static_cast<uint32_t*>(bits);
    const float cx = px * 0.5f, cy = px * 0.40f, hw = px * 0.44f, hh = px * 0.19f, r = hh;
    const float thick = std::max(1.2f, px / 11.f);
    for (int y = 0; y < px; ++y)
        for (int x = 0; x < px; ++x) {
            const float qx = std::fabs((float)x + 0.5f - cx) - (hw - r), qy = std::fabs((float)y + 0.5f - cy) - (hh - r);
            const float d = std::sqrt(std::max(qx, 0.f) * std::max(qx, 0.f) + std::max(qy, 0.f) * std::max(qy, 0.f)) + std::min(std::max(qx, qy), 0.f) - r;
            const float outer = std::clamp(0.5f - d, 0.f, 1.f);
            const float inner = std::clamp(0.5f - (d + thick), 0.f, 1.f);
            const float ring = std::max(0.f, outer - inner);
            const uint32_t a = (uint32_t)(outer * 255.f), c = (uint32_t)(ring * 255.f);  // premultiplied: white ring over a black fill
            p[y * px + x] = (a << 24) | (c << 16) | (c << 8) | c;
        }
    HBITMAP mask = CreateBitmap(px, px, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color;
    ii.hbmMask = mask;
    HICON ic = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return ic;
}
}  // namespace

void NotchWindow::AddTray() {
    if (!hwnd_ || !cfg_.trayIcon || trayAdded_) return;
    if (!trayIconH_) trayIconH_ = MakeTrayIcon(std::max(16, GetSystemMetrics(SM_CXSMICON)));
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = trayIconH_ ? trayIconH_ : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"mydock");
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
        trayAdded_ = true;
    }
}

void NotchWindow::RemoveTray() {
    if (trayAdded_ && hwnd_) {
        NOTIFYICONDATAW nid{sizeof(nid)};
        nid.hWnd = hwnd_;
        nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
    }
    trayAdded_ = false;
    if (trayIconH_) { DestroyIcon(trayIconH_); trayIconH_ = nullptr; }
}

void NotchWindow::OnTray(WPARAM, LPARAM l) {
    switch (LOWORD(l)) {
        case NIN_SELECT:        // left click: hide / show
        case NIN_KEYSELECT:
            SetUserHidden(!userHidden_);
            break;
        case WM_CONTEXTMENU:    // right click: the same menu as on the notch
            ShowContextMenu();
            break;
        default: break;
    }
}

void NotchWindow::SetUserHidden(bool hide) {
    if (hide) {
        if (userHidden_ || hiding_) return;
        if (dormant_ || !hwnd_) { userHidden_ = true; ApplyGuard(guard_); return; }
        hiding_ = true;          // fade and tuck the pill away first; the tick finishes the job
        Collapse();
        Retarget();
        return;
    }
    if (hiding_) { hiding_ = false; Retarget(); return; }  // changed our mind mid-fade
    if (!userHidden_) return;
    userHidden_ = false;
    ApplyGuard(guard_);
    if (!dormant_) {  // grow back in from a small, faint pill
        sw_.x = IdleWidth() * 0.7f;
        sh_.x = kIdleH * 0.45f;
        sop_.x = 0.f;
        Retarget();
    }
}

void NotchWindow::SetDnd(unsigned long long ms) {
    userDnd_ = true;
    KillTimer(hwnd_, IDT_DND);
    dndEndFt_ = 0;
    if (ms > 0) {
        SetTimer(hwnd_, IDT_DND, (UINT)std::min<unsigned long long>(ms, 0x7FFFFFFEull), nullptr);
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        dndEndFt_ = (((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime) + ms * 10000ull;
    }
    StartAnim();
    Invalidate();
}

void NotchWindow::ClearDnd() {
    KillTimer(hwnd_, IDT_DND);
    userDnd_ = false;
    dndEndFt_ = 0;
    StartAnim();
    Invalidate();
}

// Fixes whatever stops notification reading: blocked -> Windows' own switch; no identity -> run the one-time registration.
void NotchWindow::SetupNotifications() {
    if (notifListener_.GetState() == NotifListener::State::Denied) {
        ShellExecuteW(nullptr, L"open", L"ms-settings:privacy-notifications", nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    dir.resize(dir.find_last_of(L'\\') == std::wstring::npos ? 0 : dir.find_last_of(L'\\'));
    const std::wstring easy = dir + L"\\enable-notifications.ps1";  // the installer's signed package: no Windows SDK needed
    if (GetFileAttributesW(easy.c_str()) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW((dir + L"\\mydock.msix").c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (MessageBoxW(hwnd_, L"Windows will ask for permission once.\nAfterwards quit mydock from the tray and start it again.\n\nContinue?", L"Allow notification reading", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return;
        const std::wstring a = L"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + easy + L"\"";
        ShellExecuteW(nullptr, L"runas", L"powershell.exe", a.c_str(), dir.c_str(), SW_HIDE);
        return;
    }
    const std::wstring script = dir + L"\\register.ps1";
    if (GetFileAttributesW(script.c_str()) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW((dir + L"\\AppxManifest.xml").c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(hwnd_, L"register.ps1 and AppxManifest.xml need to be in the same folder as mydock.exe.\nThey come with the download (the 'package' files).", L"mydock", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (MessageBoxW(hwnd_, L"Windows will ask for permission once, then a setup window runs.\nWhen it says \"Registered\", quit mydock and start it again.\n\nContinue?", L"Set up notification reading", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return;
    const std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -NoExit -File \"" + script + L"\"";
    ShellExecuteW(nullptr, L"runas", L"powershell.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
}

void NotchWindow::ShowContextMenu() {
    // milliseconds until the next 08:00 local time (for "until tomorrow")
    auto msUntil8 = [] {
        SYSTEMTIME st;
        GetLocalTime(&st);
        long long now = (st.wHour * 3600 + st.wMinute * 60 + st.wSecond) * 1000ll + st.wMilliseconds;
        long long at = 8 * 3600 * 1000ll;
        if (now >= at) at += 24 * 3600 * 1000ll;
        return (unsigned long long)(at - now);
    };
    std::vector<MenuEntry> m;
    m.push_back({30, userHidden_ ? L"Show mydock" : L"Hide for now", false, true, false});
    m.push_back({0, L"", false, true, true});
    if (userDnd_) {
        std::wstring t = L"Turn off Do Not Disturb";
        if (dndEndFt_) {
            FILETIME ft{(DWORD)dndEndFt_, (DWORD)(dndEndFt_ >> 32)}, lft;
            SYSTEMTIME st;
            if (FileTimeToLocalFileTime(&ft, &lft) && FileTimeToSystemTime(&lft, &st)) {
                wchar_t b[48];
                swprintf_s(b, L"Turn off Do Not Disturb (until %02d:%02d)", st.wHour, st.wMinute);
                t = b;
            }
        }
        m.push_back({2, t, true, true, false});
    } else {
        m.push_back({20, L"Do Not Disturb for 30 minutes", false, true, false});
        m.push_back({21, L"Do Not Disturb for 1 hour", false, true, false});
        m.push_back({22, L"Do Not Disturb until tomorrow", false, true, false});
        m.push_back({23, L"Do Not Disturb until I turn it off", false, true, false});
    }
    m.push_back({0, L"", false, true, true});
    {   // reading other apps' notifications: say plainly what state it is in, and offer the fix
        using NS = NotifListener::State;
        const NS ns = cfg_.notifListen ? notifListener_.GetState() : NS::Off;
        const wchar_t* line = !cfg_.notifListen ? L"Reading notifications: turned off in settings"
                            : ns == NS::On ? L"Reading notifications: on"
                            : ns == NS::NoIdentity ? L"Reading notifications: needs one-time setup"
                            : ns == NS::Denied ? L"Reading notifications: blocked in Windows"
                            : ns == NS::Failed ? L"Reading notifications: failed to start"
                            : L"Reading notifications: starting\u2026";
        m.push_back({40, line, false, false, false});
        if (cfg_.notifListen && (ns == NS::NoIdentity || ns == NS::Denied || ns == NS::Failed))
            m.push_back({41, ns == NS::Denied ? L"Allow in Windows settings\u2026" : L"Set up notification reading\u2026", false, true, false});
    }
    if (!cfg_.updateSeen.empty() && IsNewerVersion(cfg_.updateSeen))
        m.push_back({43, L"Download mydock " + cfg_.updateSeen + L"\u2026", false, true, false});
    m.push_back({42, L"Settings\u2026", false, true, false});
    m.push_back({4, L"Mark all read", false, unread_ != 0, false});
    m.push_back({5, L"Clear notifications", false, notifHist_, false});
    m.push_back({0, L"", false, true, true});
    m.push_back({1, L"Quit mydock", false, true, false});
    const UINT id = RunMenu(m);
    switch (id) {
        case 1: PostQuitMessage(0); break;
        case 2: ClearDnd(); break;
        case 20: SetDnd(30ull * 60 * 1000); break;
        case 21: SetDnd(60ull * 60 * 1000); break;
        case 22: SetDnd(msUntil8()); break;
        case 23: SetDnd(0); break;
        case 30: SetUserHidden(!userHidden_); break;
        case 41: SetupNotifications(); break;
        case 43: ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL); break;
        case 42: {  // the settings app lives next to mydock.exe
            wchar_t exe[MAX_PATH];
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring d = exe;
            d.resize(d.find_last_of(L'\\') == std::wstring::npos ? 0 : d.find_last_of(L'\\'));
            ShellExecuteW(nullptr, L"open", (d + L"\\mydock_control.exe").c_str(), nullptr, d.c_str(), SW_SHOWNORMAL);
            break;
        }
        case 4: MarkNotifsRead(); break;
        case 5: ClearNotifs(); break;
        default: break;
    }
    ArmHoverIfOver();
}

// Right-click on a clipboard row. The row is found again by id afterwards: the list can change while the menu is open.
void NotchWindow::ShowClipMenu(int clipIdx) {
    const auto& clips = shelf_.Clips();
    if (clipIdx < 0 || clipIdx >= (int)clips.size()) return;
    const ClipEntry& e = clips[(size_t)clipIdx];
    const uint32_t cid = e.id;
    const std::wstring src = e.src;
    std::wstring srcName = src.empty() ? L"this app" : src;
    if (srcName.size() > 4 && srcName.compare(srcName.size() - 4, 4, L".exe") == 0) srcName.resize(srcName.size() - 4);
    std::vector<MenuEntry> m = {{1, L"Paste", false, true, false},
                                {2, L"Copy", false, true, false},
                                {0, L"", false, true, true},
                                {3, e.pinned ? L"Unpin" : L"Pin to top", false, true, false}};
    if (e.image) m.push_back({4, L"Send to shelf", false, true, false});
    m.push_back({0, L"", false, true, true});
    m.push_back({5, L"Delete", false, true, false});
    m.push_back({6, L"Don't record " + srcName, false, !src.empty(), false});
    const UINT id = RunMenu(m);
    const int i = shelf_.IndexOfClipId(cid);
    if (!id || i < 0) { ArmHoverIfOver(); return; }
    switch (id) {
        case 1: PasteClip((size_t)i); break;
        case 2:
            if (shelf_.CopyClip((size_t)i)) {
                flashClip_ = i;
                flashPasted_ = false;
                SetTimer(hwnd_, IDT_FLASH, 450, nullptr);
            }
            break;
        case 3: shelf_.TogglePin((size_t)i); break;
        case 4: shelf_.ClipToShelf((size_t)i); break;
        case 5: shelf_.RemoveClip((size_t)i); break;
        case 6:
            if (!src.empty()) {
                if (!ContainsNoCase(cfg_.clipExcludeExes, src)) cfg_.clipExcludeExes.push_back(src);
                shelf_.SetExcludeExes(cfg_.clipExcludeExes);
                shelf_.RemoveClipsFrom(src);
                cfg_.Save();  // the control app and the next start see it too
            }
            break;
        default: break;
    }
    ClampClip();
    ClearHover();
    Invalidate();
}

// Right-click on a shelf tile: like Explorer, an unselected tile becomes the selection first.
void NotchWindow::ShowTileMenu(int tileIdx) {
    const auto& items = shelf_.Items();
    if (tileIdx < 0 || tileIdx >= (int)items.size()) return;
    const uint32_t tid = items[(size_t)tileIdx].id;
    const bool wasSel = sel_.count(tid) > 0;
    if (!wasSel) {
        sel_.clear();
        sel_.insert(tid);
        Invalidate();
    }
    const bool zip = items[(size_t)tileIdx].IsZip();
    const size_t nsel = sel_.size();
    wchar_t zipLbl[48], rmLbl[48];
    if (nsel > 1) swprintf_s(zipLbl, L"Zip %zu selected\u2026", nsel);
    else wcscpy_s(zipLbl, L"Zip\u2026");
    if (nsel > 1) swprintf_s(rmLbl, L"Remove %zu from shelf", nsel);
    else wcscpy_s(rmLbl, L"Remove from shelf");
    std::vector<MenuEntry> m = {{1, L"Open", false, nsel == 1, false},
                                {2, L"Show in folder", false, nsel == 1, false},
                                {3, L"Copy path", false, nsel == 1, false},
                                {0, L"", false, true, true},
                                {4, zipLbl, false, !shelf_.ZipBusy() && !zip, false}};
    if (zip && nsel == 1) m.push_back({5, L"Rename", false, true, false});
    if (nsel == 1 && !items[(size_t)tileIdx].isDir && !zip) {  // convert: the result lands on the shelf
        bool toPdf = false, toDocx = false, toJpg = false;
        ConvertOptions(items[(size_t)tileIdx].path, toPdf, toDocx, toJpg);
        if (toPdf || toDocx || toJpg) m.push_back({0, L"", false, true, true});
        if (toPdf) m.push_back({7, L"Convert to PDF", false, true, false});
        if (toDocx) m.push_back({8, L"Convert to Word", false, true, false});
        if (toJpg) m.push_back({9, L"Convert to JPG", false, true, false});
    }
    m.push_back({0, L"", false, true, true});
    m.push_back({6, rmLbl, false, true, false});
    const UINT id = RunMenu(m);
    const int i = shelf_.IndexOfId(tid);
    if (!id || i < 0) { ArmHoverIfOver(); return; }
    const std::wstring path = shelf_.Items()[(size_t)i].path;
    switch (id) {
        case 1:
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            Collapse();
            break;
        case 2:
            ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            Collapse();
            break;
        case 3: shelf_.SetClipboardText(path); break;
        case 4: OnDockButton(DockBtn::Zip); break;
        case 5: {
            std::wstring base = shelf_.Items()[(size_t)i].Name();
            if (base.size() > 4) base.resize(base.size() - 4);  // strip ".zip"
            BeginEdit(2, base, tid);
            break;
        }
        case 7:
        case 8:
        case 9:
            ShowToast(id == 7 ? L"Converting to PDF\u2026" : id == 8 ? L"Converting to Word\u2026" : L"Converting to JPG\u2026", IconKind::Tray, false, 2.5f);
            ConvertAsync(hwnd_, WM_CONVERT, path, id == 7 ? ConvTarget::Pdf : id == 8 ? ConvTarget::Docx : ConvTarget::Jpg, true);
            break;
        case 6: {
            const std::vector<uint32_t> ids = SelectedIds();
            for (size_t k = ids.size(); k-- > 0;) {
                const int idx = shelf_.IndexOfId(ids[k]);
                if (idx >= 0) shelf_.RemoveAt((size_t)idx, true);
            }
            AfterRemove();
            break;
        }
        default: break;
    }
    Invalidate();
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
    NotifyTail(true);
}

void NotchWindow::NotifyTail(bool banner) {
    if (notifOpen_) { notifs_.back().read = true; notifScrollT_ = 0.f; StartAnim(); return; }  // already looking at it
    ++unread_;
    if (!banner) { SyncBanner(); StartAnim(); return; }  // "bell only": counted and listed, no banner
    if (expanded_) { chipT0_ = NowSec(); SetTimer(hwnd_, IDT_CHIP, (UINT)(kChipSec * 1000) + 60, nullptr); }
    notifHist_ = true;
    QueryPerformanceCounter(&notifT0_);
    if (guard_.mode == ContextMode::FullscreenVideo && !expanded_) {  // fullscreen: only a tiny pill with a swinging bell
        SetTimer(hwnd_, IDT_MINI, (UINT)(kMiniSec * 1000.f) + 80, nullptr);
        Retarget();
    }
    SyncBanner();
    StartAnim();
}

int NotchWindow::NotifMode(const NotifMsg& m) const {
    std::wstring appKey = m.app;
    for (auto& c : appKey) c = (wchar_t)towlower(c);
    int mode = 0;  // 0 show, 1 bell only, 2 mute
    for (const auto& r : cfg_.notifRules) {
        const size_t eq = r.rfind(L'=');
        if (eq == std::wstring::npos || r.compare(0, eq, appKey) != 0) continue;
        std::wstring v = r.substr(eq + 1);
        const size_t at = v.find(L'@');  // "bell@<epoch>": quiet only until then
        if (at != std::wstring::npos) {
            if ((long long)time(nullptr) >= wcstoll(v.c_str() + at + 1, nullptr, 10)) continue;
            v.erase(at);
        }
        mode = v == L"mute" ? 2 : v == L"bell" ? 1 : 0;
    }
    return mode;
}

// lowercase letters and digits only: "Anna: Hi there!" and "anna hi there" compare equal
static std::wstring NormText(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) if (iswalnum(c)) o.push_back((wchar_t)towlower(c));
    return o;
}

static bool IsPhoneLink(const std::wstring& app) {
    std::wstring a = app;
    for (auto& c : a) c = (wchar_t)towlower(c);
    return a.find(L"phone link") != std::wstring::npos || a.find(L"your phone") != std::wstring::npos;
}

static bool ForegroundIsChatApp() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (!pid) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t buf[MAX_PATH];
    DWORD n = MAX_PATH;
    std::wstring exe;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) exe.assign(buf, n);
    CloseHandle(p);
    const size_t at = exe.find_last_of(L'\\');
    if (at != std::wstring::npos) exe.erase(0, at + 1);
    for (auto& c : exe) c = (wchar_t)towlower(c);
    for (const wchar_t* k : {L"whatsapp", L"telegram", L"signal", L"discord", L"messenger", L"viber", L"wechat", L"line"})
        if (exe.find(k) != std::wstring::npos) return true;
    return false;
}

void NotchWindow::OnListenedNotif(std::unique_ptr<NotifMsg> m) {
    if (!m) return;
    if (m->removed) { RemoveWinNotif(m->id); return; }
    if (NotifMode(*m) == 2) return;
    if (IsPhoneLink(m->app)) {  // "You have multiple notifications from WhatsApp": show it as that app, with its own icon
        const std::wstring pre = L"You have multiple notifications from ";
        if (m->title.compare(0, pre.size(), pre) == 0 && m->title.size() > pre.size()) {
            const std::wstring src = m->title.substr(pre.size());
            m->title = src;
            m->body = L"New messages";
            std::vector<LItem> hits;
            launcher_.Search(src, {}, hits);
            for (const LItem& h : hits)
                if (h.kind == LKind::App && _wcsicmp(h.title.c_str(), src.c_str()) == 0) { m->target = h.target; break; }
        }
    }
    const ULONGLONG now = GetTickCount64();
    const std::wstring body = NormText(m->body.empty() ? m->title : m->body);
    const std::wstring all = NormText(m->title + m->body);
    // The same message often comes from the chat app on this PC and from Phone Link. The desktop app wins:
    // a Phone Link copy is dropped when the real one was seen in the last 30 s, and otherwise waits 1.5 s for it.
    for (auto it = seenDesk_.begin(); it != seenDesk_.end();) it = now - it->t > 30000 ? seenDesk_.erase(it) : it + 1;
    auto same = [&](const std::wstring& a2, const std::wstring& b2) {
        return b2.size() >= 3 && (a2 == b2 || a2.find(b2) != std::wstring::npos);
    };
    if (IsPhoneLink(m->app)) {
        for (const NotifSeen& s : seenDesk_)
            if (same(all, s.body) || same(s.all, body)) return;  // already shown by the desktop app
        heldPL_.emplace_back(std::move(m), now);
        SetTimer(hwnd_, IDT_PLHOLD, 1500, nullptr);
        return;
    }
    seenDesk_.push_back({all, body, now});
    for (auto it = heldPL_.begin(); it != heldPL_.end();) {  // a held Phone Link copy of this one: the original arrived, drop the copy
        const std::wstring pb = NormText(it->first->body.empty() ? it->first->title : it->first->body), pa = NormText(it->first->title + it->first->body);
        if (same(pa, body) || same(all, pb)) it = heldPL_.erase(it);
        else ++it;
    }
    DeliverNotif(std::move(m));
}

void NotchWindow::FlushHeldPL() {
    const ULONGLONG now = GetTickCount64();
    for (auto it = heldPL_.begin(); it != heldPL_.end();) {
        if (now - it->second >= 1400) {
            std::unique_ptr<NotifMsg> m = std::move(it->first);
            it = heldPL_.erase(it);
            DeliverNotif(std::move(m));
        } else ++it;
    }
    if (heldPL_.empty()) KillTimer(hwnd_, IDT_PLHOLD);
}

void NotchWindow::DeliverNotif(std::unique_ptr<NotifMsg> m) {
    int mode = NotifMode(*m);
    if (mode == 2) return;
    // An identical message twice within 8 s is shown once.
    const uint64_t key = std::hash<std::wstring>{}(m->title + L"\x1f" + m->body);
    const ULONGLONG now = GetTickCount64();
    for (auto it = recentNotif_.begin(); it != recentNotif_.end();) {
        if (now - it->second > 8000) it = recentNotif_.erase(it);
        else if (it->first == key) return;
        else ++it;
    }
    recentNotif_.emplace_back(key, now);
    // A flood (a group chat catching up, a backlog after wake) must not machine-gun banners: after 4 in 2.5 s the rest only ring the bell.
    for (auto it = notifBurst_.begin(); it != notifBurst_.end();) it = now - *it > 2500 ? notifBurst_.erase(it) : it + 1;
    notifBurst_.push_back(now);
    if (notifBurst_.size() > 4 && mode == 0) mode = 1;
    if (mode == 0 && cfg_.phoneLinkQuiet && IsPhoneLink(m->app) && ForegroundIsChatApp()) mode = 1;  // you are reading that chat on this PC: Phone Link only rings the bell
    if (!m->app.empty()) {  // the installed app of that name gives the surest icon (a toast's own app id sometimes resolves to a plain folder icon)
        std::vector<LItem> hits;
        launcher_.Search(m->app, {}, hits);
        for (const LItem& h : hits)
            if (h.kind == LKind::App && _wcsicmp(h.title.c_str(), m->app.c_str()) == 0) { m->target = h.target; break; }
    }
    std::wstring title = m->title.empty() ? m->body : m->title;
    if (title.size() > 120) { title.resize(117); title += L"..."; }
    std::wstring prev = m->title.empty() ? L"" : m->body;
    if (!m->app.empty() && !m->title.empty() && _wcsicmp(m->title.c_str(), m->app.c_str()) == 0 && !m->body.empty()) {
        // the app put its own name where the sender should be: the first line of the text is the sender
        const size_t sp = m->body.find(L" / ");
        title = sp == std::wstring::npos ? m->body : m->body.substr(0, sp);
        prev = sp == std::wstring::npos ? L"" : m->body.substr(sp + 3);
        if (title.size() > 120) { title.resize(117); title += L"..."; }
    }
    for (auto& ch : prev) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    if (prev.size() > 220) prev.resize(220);
    AddNotification(m->app.empty() ? L"Notification" : m->app, title, m->target, m->id, prev);
    if (m->silent) {  // old news: in the list, but read and silent
        if (!notifs_.empty() && !notifs_.back().read) { notifs_.back().read = true; if (unread_ > 0) --unread_; }
        notifHist_ = true;
        SyncBanner();
        Invalidate();
        return;
    }
    NotifyTail(mode == 0);
}

// Cleared in Windows (swiped away, Clear all, opened there, or REPLACED by the app: chat apps swap their toast for the newest
// message). It is marked read, but it stays in the notch list, so a friend's earlier texts do not vanish when the next one lands.
// (It leaves the list only when you dismiss it here.)
void NotchWindow::RemoveWinNotif(uint32_t id) {
    if (!id) return;
    for (size_t i = 0; i < notifs_.size(); ++i) {
        if (notifs_[i].winId != id) continue;
        if (!notifs_[i].read) {
            notifs_[i].read = true;
            if (unread_ > 0) --unread_;
        }
        notifs_[i].winId = 0;  // Windows no longer has it: nothing to dismiss there later
        RebuildNotifRows();
        SyncBanner();
        StartAnim();
        Invalidate();
        return;
    }
}

void NotchWindow::AddNotification(const std::wstring& app, const std::wstring& title, const std::wstring& target, uint32_t winId, const std::wstring& body) {
    NotifLine nl;
    nl.winId = winId;
    nl.body = body;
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
    nl.when = (long long)time(nullptr);
    notifs_.push_back(std::move(nl));
    if (notifs_.size() > 50) notifs_.erase(notifs_.begin());
    RebuildNotifRows();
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

int NotchWindow::NotifRowAt(int x, int y, int* part) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    if (part) *part = 0;
    const float top = kNotifTop, bottom = sh_.x - 8.f;
    if (!notifOpen_ || yl < top || yl > bottom || xl < 10.f || xl > sw_.x - 10.f) return -1;
    const float f = (yl - top) / kNotifRowH + notifScroll_;
    const int i = (int)std::floor(f);
    if (i < 0 || i >= (int)nrows_.size()) return -1;
    const float ry = (f - (float)i) * kNotifRowH;  // inside the row card (2 .. rowH-8)
    if (ry > kNotifRowH - 6.f) return -1;
    if (part) {
        const float cr = sw_.x - 10.f, by = 2.f + 15.f;
        auto hitAt = [&](float cx) { return std::fabs(xl - cx) <= 13.f && std::fabs(ry - by) <= 13.f; };
        if (hitAt(cr - 24.f)) *part = 1;
        else if (hitAt(cr - 52.f)) *part = 2;
        else if (nrows_[(size_t)i].kind == 1 && xl >= cr - 56.f && xl <= cr - 4.f && ry >= kNotifRowH - 32.f) *part = 3;  // the "+3" / "-4" chip folds and unfolds the stack
    }
    return i;
}

// ---- Control Center slide
bool NotchWindow::OnControlsSlide() const {
    return expanded_ && slideIndex_ >= 0 && slideIndex_ < (int)slideIds_.size() && slideIds_[slideIndex_] == L"controls" &&
           std::fabs(sslide_.x - (float)slideIndex_) < 0.05f && !clipOpen_ && !launchOpen_ && !editMode_;
}

int NotchWindow::CtrlHitAt(int x, int y) const {
    if (!OnControlsSlide()) return -1;
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    const float w = sw_.x;
    if (std::fabs(yl - kCtrlVolY) <= 13.f) {
        if (xl >= 24.f && xl <= 50.f) return 101;
        if (xl >= kCtrlVolPad - 8.f && xl <= w - kCtrlVolPad + 8.f) return 100;
    }
    if (std::fabs(yl - kCtrlStatsY) <= 9.f && xl >= 24.f && xl <= w - 24.f) {
        if (ctrlBright_ >= 0.f) return xl >= kCtrlVolPad - 8.f && xl <= w - kCtrlVolPad + 8.f ? 103 : -1;
        return 102;
    }
    if (ctrlPanelA_ > 0.5f) {
        for (size_t i = 0; i < ctrlApps_.size() && i < 3; ++i) {
            const float y0 = kCtrlAppY0 + (float)i * kCtrlAppStep;
            if (yl >= y0 && yl <= y0 + 17.f && xl >= w - 92.f && xl <= w - 30.f) return 200 + (int)i;
        }
        return -1;
    }
    for (int r = 0; r < 2; ++r)
        if (yl >= CtrlTileY(r) && yl <= CtrlTileY(r) + kCtrlTileH)
            for (int c = 0; c < kCtrlCols; ++c)
                if (xl >= CtrlTileX(w, c) && xl <= CtrlTileX(w, c) + kCtrlTileW) return r * kCtrlCols + c;
    return -1;
}

// The speakers, mic, power plan and the CPU / RAM numbers are only looked at while this slide is on screen (about once a
// second, from its own timer); nothing runs when it is not.
void NotchWindow::RefreshCtrl(bool force) {
    if (!force && (ctrlDrag_ || NowSec() - ctrlT_ < 0.5)) return;
    ctrlT_ = NowSec();
    if (!ctrlTimer_) { SetTimer(hwnd_, IDT_CTRL, 1000, nullptr); ctrlTimer_ = true; }
    const SysVol sv = SysVolumeGet();
    if (!ctrlDrag_) {
        ctrlVol_ = sv.ok ? sv.level : -1.f;
        ctrlMuted_ = sv.ok && sv.muted;
    }
    const MicInfo mi = MicQuery();
    ctrlMic_ = !mi.present ? -1 : mi.muted ? 1 : 0;
    cpuPct_ = CpuPercent();
    ramPct_ = RamPercent();
    powerMode_ = PowerModeGet();
    batt_ = BatteryStatus();
    if (!brightNone_ && !ctrlBrDrag_ && NowSec() - brightT_ > 4.0) {  // laptop brightness, on a worker thread
        brightT_ = NowSec();
        BrightnessAsync(hwnd_, WM_BRIGHT, -1);
    }
    if (!radioBusy_ && NowSec() - radioT_ > 3.0) {  // Wi-Fi / Bluetooth state, on a worker thread
        radioBusy_ = true;
        radioT_ = NowSec();
        RadioAsync(hwnd_, WM_RADIO, kRadioQuery);
    }
    if (ctrlPanel_) {
        ctrlApps_.clear();
        for (const AppMem& m : TopApps(3)) ctrlApps_.push_back(CtrlApp{m.title, m.exe, m.mb});
    }
    if (ctrlConfirm_ >= 0 && NowSec() - ctrlConfirmT_ > 3.0) ctrlConfirm_ = -1;
    if (force) { StartAnim(); Invalidate(); }
}

void NotchWindow::SetBrightAt(int x) {
    float xl, yl;
    ToPillLocal(x, 0, xl, yl);
    const float x0 = kCtrlVolPad, x1 = sw_.x - kCtrlVolPad;
    const float v = std::clamp((xl - x0) / std::max(1.f, x1 - x0), 0.05f, 1.f);  // never fully dark
    if (ctrlBright_ >= 0.f && std::fabs(v - ctrlBright_) < 0.01f) return;
    ctrlBright_ = v;
    BrightnessAsync(hwnd_, WM_BRIGHT, (int)std::lround(v * 100.f));
    Invalidate();
}

void NotchWindow::ShowOutputMenu() {
    const auto devs = OutputDevices();
    if (devs.empty()) { ShowToast(L"No sound devices found", IconKind::Headphones, false, 1.8f); return; }
    std::vector<MenuEntry> m;
    for (size_t i = 0; i < devs.size(); ++i) m.push_back({(UINT)(1000 + i), devs[i].name, devs[i].isDefault, true, false});
    const UINT id = RunMenu(m);
    if (id < 1000 || id >= 1000 + devs.size()) return;
    const OutDev& d = devs[id - 1000];
    if (d.isDefault) return;
    long hr = 0;
    std::wstring nm = d.name;
    if (nm.size() > 24) nm = nm.substr(0, 23) + L"\u2026";  // the toast is only so wide
    if (SetDefaultOutput(d.id, &hr)) ShowToast(L"Sound: " + nm, IconKind::Headphones, false, 2.2f);
    else {
        wchar_t code[40];
        swprintf_s(code, L"Could not switch (%08lX)", (unsigned long)hr);
        ShowToast(code, IconKind::Headphones, true, 3.f);
    }
    RefreshCtrl(true);
}

void NotchWindow::SetSysVolAt(int x) {
    float xl, yl;
    ToPillLocal(x, 0, xl, yl);
    const float x0 = kCtrlVolPad, x1 = sw_.x - kCtrlVolPad;
    const float v = std::clamp((xl - x0) / std::max(1.f, x1 - x0), 0.f, 1.f);
    if (ctrlVol_ >= 0.f && std::fabs(v - ctrlVol_) < 0.01f && v > 0.f && v < 1.f) return;
    ctrlVol_ = v;
    ctrlMuted_ = false;
    SysVolumeSet(v);
    Invalidate();
}

void NotchWindow::SetGameMode(bool on) {
    if (on == gameMode_) return;
    gameMode_ = on;
    if (on) {  // the notch goes quiet, the PC stays awake, and (plugged in) Windows runs its Best performance mode
        gamePrevDnd_ = userDnd_;
        if (!userDnd_) SetDnd(0);
        gamePrevAwake_ = awake_;
        awake_ = true;
        KeepAwake(true);
        gameBoosted_ = false;
        const int cur = PowerModeGet();
        if (cfg_.gameBoost && cur >= 0 && BatteryStatus().onAc && cur != 3) {  // never on battery; it is a setting Windows already has, not a new plan
            gamePrevMode_ = cur;
            gameBoosted_ = PowerModeSet(3);
        }
        ShowToast(gameBoosted_ ? L"Game mode: notch silent, PC awake, best performance" : L"Game mode: notch silent, PC stays awake", IconKind::Gamepad, false, 2.6f);
    } else {
        if (!gamePrevDnd_) ClearDnd();
        if (!gamePrevAwake_) { awake_ = false; KeepAwake(false); }
        if (gameBoosted_) { PowerModeSet(gamePrevMode_); gameBoosted_ = false; }
        ShowToast(L"Game mode off", IconKind::Gamepad, false, 1.6f);
    }
    RefreshCtrl(true);
}

void NotchWindow::CtrlTileAction(int i) {
    switch (i) {
        case 0:
            if (ctrlMic_ < 0) { ShowToast(L"No microphone found", IconKind::Mic, false, 1.6f); return; }
            MicToggleMute();
            PollMic();
            RefreshCtrl(true);
            return;
        case 1: SetGameMode(!gameMode_); return;
        case 2:
            awake_ = !awake_;
            KeepAwake(awake_);
            ShowToast(awake_ ? L"Screen stays awake" : L"Sleep as usual", IconKind::Cup, false, 1.6f);
            Invalidate();
            return;
        case 3: RadioAsync(hwnd_, WM_RADIO, kRadioToggleWifi); return;  // the answer comes back as WM_RADIO
        case 4: RadioAsync(hwnd_, WM_RADIO, kRadioToggleBt); return;
        case 5: RadioAsync(hwnd_, WM_RADIO, kRadioToggleHotspot); return;  // mobile hotspot: share this PC's connection
        case 6: RadioAsync(hwnd_, WM_RADIO, kRadioToggleAll); return;   // airplane mode: every radio off / back on
        case 7: ShowOutputMenu(); return;
        case 8: ShellExecuteW(nullptr, L"open", L"ms-settings:batterysaver", nullptr, nullptr, SW_SHOWNORMAL); Collapse(); return;
        case 9: Collapse(); SendWinChord(true, 'L'); return;   // live captions (Win+Ctrl+L)
        case 10: Collapse(); SendWinChord(false, 'K'); return; // cast to a screen (Win+K)
        case 11:
            ctrlPanel_ = !ctrlPanel_;
            ctrlConfirm_ = -1;
            RefreshCtrl(true);
            return;
        default:
            if (i >= 200 && i < 203 && (size_t)(i - 200) < ctrlApps_.size()) {  // an app in the memory list: a second tap closes it
                const int k = i - 200;
                if (ctrlConfirm_ == k && NowSec() - ctrlConfirmT_ < 3.0) {
                    CloseApp(ctrlApps_[(size_t)k].exe);
                    ctrlConfirm_ = -1;
                    ShowToast(L"Asked " + ctrlApps_[(size_t)k].name + L" to close", IconKind::Chip, false, 1.8f);
                } else { ctrlConfirm_ = k; ctrlConfirmT_ = NowSec(); }
                Invalidate();
            }
            return;
    }
}

void NotchWindow::UpdateNotifHover(int x, int y) {
    int part = 0;
    const int row = NotifRowAt(x, y, &part);
    if (row != notifHover_ || part != notifHoverPart_) {
        notifHover_ = row;
        notifHoverPart_ = part;
        Invalidate();
    }
}

void NotchWindow::RebuildNotifRows() {
    nrows_.clear();
    std::vector<std::wstring> order;  // apps, the one with the newest notification first
    std::unordered_map<std::wstring, std::vector<size_t>> g;
    for (size_t i = notifs_.size(); i-- > 0;) {
        const std::wstring k = AppKey(notifs_[i].app);
        auto it = g.find(k);
        if (it == g.end()) { order.push_back(k); it = g.emplace(k, std::vector<size_t>{}).first; }
        it->second.push_back(i);
    }
    for (const auto& k : order) {
        const auto& v = g[k];
        const bool open = v.size() > 1 && openGroups_.count(k) > 0;
        nrows_.push_back(NRow{v[0], v.size() > 1 ? 1 : 0, (int)v.size(), open});
        if (open) for (size_t j = 1; j < v.size(); ++j) nrows_.push_back(NRow{v[j], 2, 0, false});
    }
    notifScrollT_ = std::clamp(notifScrollT_, 0.f, NotifMaxScroll());
    notifScroll_ = std::clamp(notifScroll_, 0.f, NotifMaxScroll());
    notifHover_ = -1;
    notifHoverPart_ = 0;
}

void NotchWindow::ToggleStack(size_t row) {
    if (row >= nrows_.size()) return;
    const std::wstring k = AppKey(notifs_[nrows_[row].ni].app);
    if (!openGroups_.erase(k)) {
        openGroups_.insert(k);
        for (auto& n : notifs_) if (AppKey(n.app) == k) n.read = true;  // opening a stack reads it
        unread_ = 0;
        for (const auto& n : notifs_) unread_ += n.read ? 0 : 1;
    }
    RebuildNotifRows();
    StartAnim();
    Invalidate();
}

void NotchWindow::DismissNotif(size_t ni) {
    if (ni >= notifs_.size()) return;
    NotifListener::Dismiss(notifs_[ni].winId);
    if (!notifs_[ni].read && unread_ > 0) --unread_;
    notifs_.erase(notifs_.begin() + (long)ni);
    notifHist_ = !notifs_.empty();
    RebuildNotifRows();
    SyncBanner();
    StartAnim();
    Invalidate();
}

void NotchWindow::DismissApp(const std::wstring& app) {
    const std::wstring k = AppKey(app);
    for (size_t i = notifs_.size(); i-- > 0;) {
        if (AppKey(notifs_[i].app) != k) continue;
        NotifListener::Dismiss(notifs_[i].winId);
        if (!notifs_[i].read && unread_ > 0) --unread_;
        notifs_.erase(notifs_.begin() + (long)i);
    }
    openGroups_.erase(k);
    notifHist_ = !notifs_.empty();
    RebuildNotifRows();
    SyncBanner();
    StartAnim();
    Invalidate();
}

float NotchWindow::BannerAlpha() const {
    if (expanded_ || unread_ <= 0 || notifs_.empty() || notifs_.back().read || NotifDnd() || guard_.mode == ContextMode::FullscreenVideo) return 0.f;
    const float t = NotifAge();  // the pill widens first (t = 0), then the app icon fades in
    if (t < 0.12f) return 0.f;
    if (t < 0.32f) return (t - 0.12f) / 0.2f;
    if (t < kPreviewSec - 0.2f) return 1.f;
    if (t < kPreviewSec) return 1.f - (t - (kPreviewSec - 0.2f)) / 0.2f;
    return 0.f;
}

// 0 sender + message, 1 sender only, 2 hidden (logo only). A rule "app#preview=N" (right-click a notification) overrides the setting.
int NotchWindow::PreviewModeFor(const std::wstring& app) const {
    std::wstring key = app;
    for (auto& c : key) c = (wchar_t)towlower(c);
    key += L"#preview";
    int mode = cfg_.notifPreview;
    for (const auto& r : cfg_.notifRules) {
        const size_t eq = r.rfind(L'=');
        if (eq != std::wstring::npos && r.compare(0, eq, key) == 0) mode = std::clamp(_wtoi(r.c_str() + eq + 1), 0, 2);
    }
    return mode;
}
bool NotchWindow::BannerCard() const { return notifs_.empty() ? cfg_.notifPreview != 2 : PreviewModeFor(notifs_.back().app) != 2; }
float NotchWindow::BannerCardH() const { return (notifs_.empty() ? cfg_.notifPreview : PreviewModeFor(notifs_.back().app)) == 0 ? 64.f : 48.f; }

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
    return !expanded_ && !dormant_ && !tmAlert_ && unread_ > 0 && !notifs_.empty() && !notifs_.back().read && !NotifDnd() && NotifAge() < kPreviewSec &&
           guard_.mode != ContextMode::FullscreenVideo;
}

void NotchWindow::ArmHoverIfOver() {
    if (expanded_ || dormant_ || microNow_ || (hoverArmed_ && NowSec() - hoverArmT_ <= 1.5f) || !cfg_.expandOnHover || !CursorOverPill()) return;
    hoverArmed_ = true;
    hoverArmT_ = NowSec();
    SetTimer(hwnd_, IDT_HOVER_IN, (UINT)cfg_.hoverDelayMs, nullptr);
}

void NotchWindow::SyncBanner() {
    const bool want = BannerWanted();
    const bool wantToast = ToastWanted();
    if (want == bannerWide_ && wantToast == toastWide_) return;
    const bool bannerChanged = want != bannerWide_;
    bannerWide_ = want;
    toastWide_ = wantToast;
    Retarget();
    if (want && bannerChanged) ArmHoverIfOver();
}

// ---- toasts (copied, battery) and the fullscreen mini pill
void NotchWindow::ShowToast(const std::wstring& text, IconKind icon, bool warn, float dur) {
    if (!hwnd_ || dormant_) return;
    toastText_ = text;
    toastSub_.clear();
    toastKind_ = 0;
    toastIcon_ = icon;
    toastWarn_ = warn;
    toastDur_ = dur;
    toastT0_ = NowSec();
    SetTimer(hwnd_, IDT_TOAST, (UINT)(dur * 1000.f) + 80, nullptr);
    SyncBanner();
    StartAnim();
}

bool NotchWindow::ToastWanted() const {
    // A toast is feedback (copied, battery), not a notification: Do Not Disturb doesn't silence it. Only a notification
    // preview, fullscreen video and the dormant states keep it away.
    return !expanded_ && !dormant_ && !tmAlert_ && !toastText_.empty() && NowSec() - toastT0_ < toastDur_ && !BannerWanted() &&
           guard_.mode != ContextMode::FullscreenVideo;
}

float NotchWindow::ToastAlpha() const {
    if (!toastWide_ || toastText_.empty()) return 0.f;
    const float t = NowSec() - toastT0_;
    if (t < 0.12f) return 0.f;                       // the pill widens first
    if (t < 0.30f) return (t - 0.12f) / 0.18f;
    if (t < toastDur_ - 0.2f) return 1.f;
    if (t < toastDur_) return 1.f - (t - (toastDur_ - 0.2f)) / 0.2f;
    return 0.f;
}

bool NotchWindow::MiniWanted() const {
    return guard_.mode == ContextMode::FullscreenVideo && !expanded_ && !dormant_ && unread_ > 0 && NotifAge() < kMiniSec;
}

void NotchWindow::CheckCopyToast(uint32_t before) {
    const uint32_t now = shelf_.ClipEvents();
    if (now == before) return;
    std::wstring sub;
    const ClipEntry* newest = nullptr;  // the entry that was just added has the highest id
    for (const auto& e : shelf_.Clips()) if (!newest || e.id > newest->id) newest = &e;
    if (newest) {
        if (newest->image) {
            sub = L"Image \u00B7 " + std::to_wstring(newest->w) + L"\u00D7" + std::to_wstring(newest->h);
        } else {
            bool space = false;
            for (wchar_t ch : newest->text) {  // one tidy line
                if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch == L' ') { space = !sub.empty(); continue; }
                if (space) { sub.push_back(L' '); space = false; }
                sub.push_back(ch);
                if (sub.size() > 24) break;
            }
            if (sub.size() > 22) { sub.resize(21); sub += L"\u2026"; }
        }
    }
    ShowToast(L"Copied", IconKind::Copy, false, 2.0f);
    toastKind_ = 1;
    toastSub_ = sub;
}

// Battery banners: WM_POWERBROADCAST is delivered to us, so there is no polling at all.
void NotchWindow::OnPower() {
    SYSTEM_POWER_STATUS ps{};
    if (!GetSystemPowerStatus(&ps) || ps.BatteryFlag == 128 /* no battery */ || ps.BatteryLifePercent > 100) return;
    const bool ac = ps.ACLineStatus == 1;
    const int pct = ps.BatteryLifePercent;
    wchar_t b[48];
    if (!batInit_) {
        batInit_ = true;
        batAc_ = ac;
        batPct_ = pct;
        batFullShown_ = ac && pct >= 100;
        return;
    }
    if (ac != batAc_) {
        batAc_ = ac;
        if (ac) swprintf_s(b, L"Charging  %d%%", pct); else swprintf_s(b, L"On battery  %d%%", pct);
        ShowToast(b, ac ? IconKind::BatteryBolt : IconKind::Battery, false, 2.6f);
    } else if (ac && pct >= 100 && !batFullShown_) {
        ShowToast(L"Fully charged", IconKind::BatteryBolt, false, 2.6f);
    } else if (!ac && pct <= 10 && !batWarn10_) {
        ShowToast(L"Battery 10%", IconKind::Battery, true, 3.2f);
    } else if (!ac && pct <= 20 && pct > 10 && !batWarn20_) {
        ShowToast(L"Battery 20%", IconKind::Battery, true, 3.2f);
    }
    if (ac) batWarn10_ = batWarn20_ = false;
    else { if (pct <= 10) batWarn10_ = true; if (pct <= 20) batWarn20_ = true; }
    batFullShown_ = ac && pct >= 100;
    batPct_ = pct;
    Invalidate();  // the home view's battery chip
}

void NotchWindow::MarkNotifsRead() {
    unread_ = 0;
    for (auto& n : notifs_) n.read = true;
    StartAnim();
}

void NotchWindow::ClearNotifs() {
    unread_ = 0;
    notifHist_ = false;
    for (const auto& n : notifs_) NotifListener::Dismiss(n.winId);  // gone from Windows' centre too
    notifs_.clear();
    openGroups_.clear();
    notifScroll_ = notifScrollT_ = 0.f;
    RebuildNotifRows();
    StartAnim();
}

void NotchWindow::OpenClipPanel() {
    if (clipOpen_ || !expanded_ || !OnClipSlide()) return;
    if (notifOpen_) CloseNotifList();
    clipOpen_ = true;
    clipPosT_ = clipPos_ = 0.f;
    selectMode_ = false;
    sel_.clear();
    ClearHover();
    StartAnim();
}

void NotchWindow::CloseClipPanel() {
    if (!clipOpen_) return;
    clipOpen_ = false;
    ClearHover();
    StartAnim();
}

void NotchWindow::OpenNotifList() {
    if (notifOpen_ || !expanded_) return;
    CloseClipPanel();
    notifOpen_ = true;
    openGroups_.clear();
    RebuildNotifRows();
    notifScroll_ = notifScrollT_ = 0.f;
    notifHover_ = -1;
    ClearHover();
    Retarget();  // the compact home notch grows to full size for the list
    StartAnim();
}

void NotchWindow::CloseNotifList() {
    if (!notifOpen_) return;
    notifOpen_ = false;  // opening and closing the list counts as reading it
    Retarget();
    MarkNotifsRead();
}

bool NotchWindow::BellHit(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    if (!(unread_ > 0 || notifHist_ || notifOpen_)) return false;
    const float bx = sw_.x - 22.f - (unread_ > 1 ? 18.f : 0.f);  // the count sits left of the bell
    return xl >= bx - 4.f && xl <= sw_.x - 8.f && yl >= 6.f && yl <= 34.f;
}

bool NotchWindow::SilentHit(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    return notifOpen_ && xl >= sw_.x - 100.f && xl <= sw_.x - 68.f && yl >= 6.f && yl <= 34.f;
}

bool NotchWindow::ClearHit(int x, int y) const {
    float xl, yl;
    ToPillLocal(x, y, xl, yl);
    return notifOpen_ && !notifs_.empty() && xl >= sw_.x - 64.f && xl <= sw_.x - 40.f && yl >= 8.f && yl <= 32.f;
}

float NotchWindow::NotifMaxScroll() const {
    return std::max(0.f, (float)nrows_.size() - (kNotifH - kNotifTop - 8.f) / kNotifRowH);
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
    if (unread_ <= 0 || userDnd_ || (guard_.dnd && guard_.mode != ContextMode::FullscreenVideo)) return 0.f;  // fullscreen video still glows with the mini bell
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
    const float amp = 22.f * (NotifDnd() && !MiniWanted() ? 0.4f : 1.f);
    return amp * std::exp(-3.8f * t) * std::sin(6.2831853f * 3.f * t) * 0.0174533f;
}

bool NotchWindow::NotifBusy() const {
    return ClockBusy() || toastWide_ != ToastWanted() || (toastWide_ && NowSec() - toastT0_ < toastDur_ + 0.05f) || (unread_ > 0 && (NotifAge() < 0.5f || (NotifAge() > kPreviewSec - 0.3f && NotifAge() < kPreviewSec + 0.1f))) || bannerWide_ != BannerWanted() ||
           std::fabs((ChipWanted() ? 1.f : 0.f) - chipA_) > 0.002f || std::fabs((notifOpen_ ? 1.f : 0.f) - notifOpenAnim_) > 0.002f || std::fabs(((ctrlPanel_ && expanded_) ? 1.f : 0.f) - ctrlPanelA_) > 0.002f || std::fabs((clipOpen_ ? 1.f : 0.f) - clipOpenAnim_) > 0.002f || std::fabs((volOpen_ ? 1.f : 0.f) - volAnim_) > 0.002f || std::fabs((lyricsOpen_ ? 1.f : 0.f) - lyrAnim_) > 0.002f || std::fabs(((MediaActive() && mi_.accent != 0) ? 1.f : 0.f) - accA_) > 0.003f || AccentBusy() || (volume_ >= 0.f && (std::fabs(volume_ - volShown_) > 0.004f || std::fabs((volume_ <= 0.01f ? 1.f : 0.f) - muteA_) > 0.01f)) || NowSec() - tmDoneT_ < 2.f || NowSec() - shelfPopT_ < 0.7f || std::fabs((float)tmMode_ - tmSegPos_) > 0.004f || std::fabs((launchOpen_ ? 1.f : 0.f) - launchA_) > 0.004f || std::fabs(launchSel_ - launchSelPos_) > 0.004f || std::fabs(LauncherScrollWant() - launchScrollPos_) > 0.004f || NowSec() - launchPopT_ < 0.5 || tmAlert_ || ((MusicIdle() || expanded_ || microNow_) && (NowSec() - trackT_ < 1.4f || NowSec() - artSwapT_ < 1.5f || NowSec() - lyrChangeT_ < 1.f)) || (lyricsOpen_ && std::fabs((float)lyrIdx_ - lyrScroll_) > 0.003f) || std::fabs(notifScrollT_ - notifScroll_) > 0.002f ||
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
    if (!expanded_ || count < 2 || sw_.x < kCompactW - 8.f) return -1;
    const NavMetrics nm = NavFor(sw_.x);
    const float gap = nm.gap, cy = sh_.x - nm.fromBottom;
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
    bool retargetAfterLauncher = false;
    {
        const float to = ChipWanted() ? 1.f : 0.f;
        chipA_ += (to - chipA_) * (1.f - std::exp(-dt / 0.10f));
        if (std::fabs(to - chipA_) < 0.004f) chipA_ = to;
    }
    {
        const float to = notifOpen_ ? 1.f : 0.f;
        notifOpenAnim_ += (to - notifOpenAnim_) * (1.f - std::exp(-dt / 0.07f));
        if (std::fabs(to - notifOpenAnim_) < 0.002f) notifOpenAnim_ = to;
        const float cp = (ctrlPanel_ && expanded_) ? 1.f : 0.f;  // the "using memory" list over the tiles
        ctrlPanelA_ += (cp - ctrlPanelA_) * (1.f - std::exp(-dt / 0.08f));
        if (std::fabs(cp - ctrlPanelA_) < 0.002f) ctrlPanelA_ = cp;
        {   // album colour: slide to the new track's colour, fade out when there is none
            const bool has = MediaActive() && mi_.accent != 0;
            const float tr = has ? (float)((mi_.accent >> 16) & 255) / 255.f : accCur_[0];
            const float tg = has ? (float)((mi_.accent >> 8) & 255) / 255.f : accCur_[1];
            const float tb = has ? (float)(mi_.accent & 255) / 255.f : accCur_[2];
            const float k = 1.f - std::exp(-dt / 0.35f);
            if (accA_ < 0.01f && has) { accCur_[0] = tr; accCur_[1] = tg; accCur_[2] = tb; }  // first colour: no slide from black
            accCur_[0] += (tr - accCur_[0]) * k; accCur_[1] += (tg - accCur_[1]) * k; accCur_[2] += (tb - accCur_[2]) * k;
            const float ta = has ? 1.f : 0.f;
            accA_ += (ta - accA_) * (1.f - std::exp(-dt / 0.3f));
            if (std::fabs(ta - accA_) < 0.003f) accA_ = ta;
        }
        if (volume_ >= 0.f) {  // slider fill and mute icon glide
            if (volShown_ < 0.f) volShown_ = volume_;
            volShown_ += (volume_ - volShown_) * (1.f - std::exp(-dt / 0.09f));
            if (std::fabs(volume_ - volShown_) < 0.004f) volShown_ = volume_;
            const float mt = volume_ <= 0.01f ? 1.f : 0.f;
            muteA_ += (mt - muteA_) * (1.f - std::exp(-dt / 0.08f));
            if (std::fabs(mt - muteA_) < 0.01f) muteA_ = mt;
        }
        {   // the clock slide's mode switch: the highlight glides to the chosen mode
            const float tp = (float)tmMode_;
            tmSegPos_ += (tp - tmSegPos_) * (1.f - std::exp(-dt / 0.07f));
            if (std::fabs(tp - tmSegPos_) < 0.004f) tmSegPos_ = tp;
        }
        {   // the launcher: the cover fades in/out, the highlight and the list glide
            const float lt2 = launchOpen_ ? 1.f : 0.f;
            const float launchBefore = launchA_;
            launchA_ += (lt2 - launchA_) * (1.f - std::exp(-dt / (launchOpen_ ? 0.075f : 0.06f)));
            if (std::fabs(lt2 - launchA_) < 0.004f) launchA_ = lt2;
            // the launcher has finished fading out: the browser's thin pill was held back until now (MicroNow waits for launchA_ = 0)
            if (launchBefore > 0.f && launchA_ <= 0.f && !launchOpen_) retargetAfterLauncher = true;
            launchSelPos_ += (launchSel_ - launchSelPos_) * (1.f - std::exp(-dt / 0.055f));
            if (std::fabs(launchSel_ - launchSelPos_) < 0.004f) launchSelPos_ = launchSel_;
            const float want = LauncherScrollWant();
            launchScrollPos_ += (want - launchScrollPos_) * (1.f - std::exp(-dt / 0.07f));
            if (std::fabs(want - launchScrollPos_) < 0.004f) launchScrollPos_ = want;
            if (!launchOpen_ && launchA_ <= 0.f && !launchRows_.empty()) { launchRows_.clear(); launchItems_.clear(); }
        }
        const float lt = lyricsOpen_ ? 1.f : 0.f;
        lyrAnim_ += (lt - lyrAnim_) * (1.f - std::exp(-dt / 0.09f));
        if (std::fabs(lt - lyrAnim_) < 0.002f) lyrAnim_ = lt;
        lyrScroll_ += ((float)lyrIdx_ - lyrScroll_) * (1.f - std::exp(-dt / 0.13f));
        if (std::fabs((float)lyrIdx_ - lyrScroll_) < 0.003f) lyrScroll_ = (float)lyrIdx_;
        const float vt = volOpen_ ? 1.f : 0.f;
        volAnim_ += (vt - volAnim_) * (1.f - std::exp(-dt / 0.07f));
        if (std::fabs(vt - volAnim_) < 0.002f) volAnim_ = vt;
        const float ct = clipOpen_ ? 1.f : 0.f;
        clipOpenAnim_ += (ct - clipOpenAnim_) * (1.f - std::exp(-dt / 0.07f));
        if (std::fabs(ct - clipOpenAnim_) < 0.002f) clipOpenAnim_ = ct;
        notifScrollT_ = std::clamp(notifScrollT_, 0.f, NotifMaxScroll());
        notifScroll_ += (notifScrollT_ - notifScroll_) * (1.f - std::exp(-dt / 0.06f));
        if (std::fabs(notifScrollT_ - notifScroll_) < 0.002f) notifScroll_ = notifScrollT_;
    }
    const float target = GlowTarget();
    glow_ += (target - glow_) * (1.f - std::exp(-dt / 0.10f));
    if (std::fabs(target - glow_) < 0.002f) glow_ = target;
    if (retargetAfterLauncher) Retarget();  // back to the thin browser pill (or whatever the context now wants)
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
    const bool moving = !(sw_.Settled() && sh_.Settled() && sop_.Settled() && sslide_.Settled() && sview_.Settled() && sext_.Settled()) || ScrollBusy() || HintBusy() || NotifBusy() || DropBusy() || (expanded_ && NowSec() - expandT0_ < 0.4f);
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

    if (hiding_ && sop_.x < 0.02f) {  // fade finished: now really go dormant (releases the renderer)
        hiding_ = false;
        userHidden_ = true;
        ApplyGuard(guard_);
        return;
    }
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
    // Height-based: the idle pill may be as wide as the compact one (music/lyrics), so width can't tell collapsed from open.
    s.progress = std::clamp((sh_.x - kIdleH) / (kCompactH - kIdleH), 0.f, 1.f);
    s.contentGate = expanded_ ? std::clamp((NowSec() - expandT0_ - 0.09f) / 0.14f, 0.f, 1.f) : 1.f;
    s.idleExt = sext_.x;
    s.slidePos = sslide_.x;
    s.slideTitles = &slideTitles_;
    s.slideIds = &slideIds_;
    s.shelfCount = (int)shelf_.Items().size();
    s.micro = microNow_ && sh_.x < 14.f;  // (stays a plain pill until it has grown back out of the sliver)
    s.launchA = launchA_;
    if (launchA_ > 0.002f) {
        s.launchRows = &launchRows_;
        s.launchText = &editText_;
        s.launchCaret = editCaret_;
        s.launchSel = launchSelPos_;
        s.launchScroll = launchScrollPos_;
        s.launchEmpty = LauncherEmptyView();
        s.launchConfirm = launchConfirm_;
        s.launchAge = (float)(NowSec() - launchT0_);
        s.launchPop = (float)(NowSec() - launchPopT_);
    }
    s.batPct = batInit_ ? batPct_ : -1;
    s.batAc = batAc_;
    if (s.shelfCount > shelfSeen_) shelfPopT_ = NowSec();
    shelfSeen_ = s.shelfCount;
    s.shelfPop = NowSec() - shelfPopT_;
    s.dragHot = dragActive_;
    s.mic = mic_;
    s.timerText = &timerText_;
    s.media = MediaActive() ? &mi_ : nullptr;
    s.srcs = &msrc_;
    s.mediaPosMs = MediaPosMs();
    s.mediaVolA = volAnim_;
    s.lyricsOn = lyricsOn_ && lyrState_ == LyricsState::Ready;
    s.idleLyric = &idleLyric_;
    s.idleLyricPrev = &idleLyricPrev_;
    s.idleLyricRoll = std::clamp((NowSec() - lyrChangeT_) / 0.34f, 0.f, 1.f);
    {   // timer slide
        static std::wstring tmText;
        tmText = TmFmt(TmValueMs(), tmMode_ == 1);
        if (editMode_ == 3) tmText = TmEditText();
        s.tmText = &tmText;
        s.tmEditing = editMode_ == 3;
        s.tmActive = tmStarted_ || tmRunning_;
        s.tmAlert = tmAlert_ ? (float)((int64_t)GetTickCount64() - tmDoneTick_) / 1000.f : -1.f;
        s.tmMode = tmMode_;
        s.tmSegPos = tmSegPos_;
        s.focusPhase = focusPhase_;
        s.focusRound = focusRound_;
        s.tmRunning = tmRunning_;
        s.tmStarted = tmStarted_;
        s.tmFrac = tmMode_ == 1 ? (float)(TmValueMs() % 60000) / 60000.f : (tmTotalMs_ > 0 ? std::clamp((float)TmValueMs() / (float)tmTotalMs_, 0.f, 1.f) : 0.f);
        s.tmPreset = -1;
        for (int i = 0; i < 4; ++i) if (tmTotalMs_ == (int64_t)kTmPresets[i] * 60000) s.tmPreset = i;
        s.tmDone = std::exp(-(NowSec() - tmDoneT_) / 0.9f);
    }
    s.prevTitle = &trkPrevTitle_;
    s.prevArtist = &trkPrevArtist_;
    s.sinceTrack = NowSec() - artSwapT_;  // the cover flip follows the cover itself changing
    s.vinylSwap = NowSec() - artSwapT_ < 1.f ? std::clamp((NowSec() - artSwapT_ - 0.14f) / 0.16f, 0.f, 1.f) : 1.f;
    s.trackRoll = std::clamp((NowSec() - trackT_) / 0.38f, 0.f, 1.f);
    s.trackPulse = std::exp(-(NowSec() - trackT_) / 0.7f);
    s.lyricPulse = std::exp(-(NowSec() - lyrChangeT_) / 0.45f);  // a swell of glow each time a new line arrives
    s.acc[0] = accCur_[0]; s.acc[1] = accCur_[1]; s.acc[2] = accCur_[2];
    s.accA = accA_;
    s.lyrics = &lyrLines_;
    s.lyrState = lyrState_;
    s.lyrA = lyrAnim_;
    s.lyrScroll = lyrScroll_;
    s.mediaVol = volShown_ >= 0.f ? volShown_ : volume_;
    s.muteA = muteA_;
    s.musicIdle = MusicIdle();
    s.mediaOn = MediaActive();
    s.vinylDeg = vinylAngle_;  // 200 deg/s = 33 1/3 rpm at full speed
    s.playA = playA_;
    s.level = level_;
    s.levelOk = meter_.Ok();
    s.musicT = NowSec();
    s.homeIdle = HomeIdle();  // also while collapsing, so "Now Playing" never peeks through the fade
    s.clockText = (!tmAlert_ || expanded_) && (cfg_.idleClock || expanded_ || s.homeIdle) ? &clockText_ : nullptr;
    s.dateText = &dateText_;
    s.clockPrev = &clockPrev_;
    s.clockRoll = std::clamp((NowSec() - clockT0_) / kRollSec, 0.f, 1.f);
    s.unread = unread_;
    s.notifHist = notifHist_;
    s.dnd = userDnd_;  // the orange dot is only for the DND you turned on yourself
    s.glow = glow_;
    s.bellRot = BellSwing();
    s.mini = MiniShown();
    s.hideIdle = guard_.mode == ContextMode::FullscreenVideo && !MiniShown();  // fading out in fullscreen: no idle clock
    s.toastText = &toastText_;
    s.toastKind = toastKind_;
    s.toastSub = &toastSub_;
    s.toastAge = NowSec() - toastT0_;
    s.toastA = ToastAlpha();
    s.toastIcon = (int)toastIcon_;
    s.toastWarn = toastWarn_;
    s.notifOpen = notifOpenAnim_;
    s.notifs = &notifs_;
    s.nrows = &nrows_;
    s.sysVol = ctrlVol_;
    s.sysMuted = ctrlMuted_;
    s.micMuted = ctrlMic_;
    s.ctrlOn = (ctrlMic_ == 1 ? 1u : 0u) | (gameMode_ ? 2u : 0u) | (awake_ ? 4u : 0u) | (radioWifi_ == 1 ? 8u : 0u) | (radioBt_ == 1 ? 16u : 0u) |
               (radioHot_ == 1 ? 32u : 0u) | (radioAir_ == 1 ? 64u : 0u) | (ctrlPanel_ ? 2048u : 0u);
    s.hotspot = radioHot_ == -1 ? -1 : 0;
    s.brightness = ctrlBright_;
    s.battPct = batt_.present ? batt_.pct : -1;
    s.battCharging = batt_.present && batt_.charging;
    s.powerMode = powerMode_;
    s.cpuPct = cpuPct_;
    s.ramPct = ramPct_;
    s.ctrlPanelA = ctrlPanelA_;
    s.ctrlApps = &ctrlApps_;
    s.ctrlConfirm = ctrlConfirm_;
    s.ctrlHover = ctrlHover_;
    s.notifHover = notifHover_;
    s.notifHoverPart = notifHoverPart_;
    s.nowTime = (long long)time(nullptr);
    s.notifScroll = notifScroll_;
    s.logoA = (expanded_ ? chipA_ : BannerAlpha()) * (1.f - std::clamp(launchA_ * 1.6f, 0.f, 1.f));  // no notification chip over the launcher
    s.logoShrink = expanded_ ? 1.f - chipA_ : 0.f;
    s.logo = (s.logoA > 0.f && !notifs_.empty()) ? &notifs_.back() : nullptr;
    s.bannerMode = notifs_.empty() ? cfg_.notifPreview : PreviewModeFor(notifs_.back().app);
    s.bannerP = (!expanded_ && BannerCard()) ? std::clamp((sh_.x - kIdleH) / (BannerCardH() - kIdleH), 0.f, 1.f) : 0.f;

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
        wchar_t b[128];
        swprintf_s(b, L"%.0f fps \u00B7 wheel %d %s %s src %d \u00B7 %hs %hs", fps_, dbgDelta_, dbgHoriz_ ? L"H" : L"V", dbgPad_ ? L"pad" : L"notch", dbgSrc_, __DATE__, __TIME__);
        dbgText_ = b;
        dbgText_ += L" \u00B7 " + media_.Debug() + (MediaActive() ? L" ON" : L" off");
        dbgText_ += std::wstring(L" \u00B7 owner: ") + OwnerName();
        if (launchOpen_) {
            wchar_t lb[96];
            swprintf_s(lb, L" \u00B7 search %.1f ms, %zu names", launchMs_, fileSearch_.IndexCount());
            dbgText_ += lb;
        }
    }
    s.debugText = showFps_ ? &dbgText_ : nullptr;
    d.view = sview_.x;
    d.clips = &shelf_.Clips();
    d.clipScroll = clipPos_;
    d.clipOpen = clipOpenAnim_;
    d.clipPaused = shelf_.Paused();
    d.flashPasted = flashPasted_;
    d.hoverClipPin = hoverClipPin_;
    if (expanded_) {
        d.hoverBtn = hoverBtn_;
        d.hoverTile = hoverTile_;
        d.hoverClose = hoverClose_;
        d.hoverClip = hoverClip_;
    }
    d.flashClip = flashClip_;
    d.selected = &sel_;
    d.dragging = draggingOut_;
    d.selectMode = selectMode_;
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
    if (!hwnd_ || passThru_) return;  // (while a click is being handed through, the empty hole stays)
    const float s = dpi_ / 96.f;
    const int winW = (int)std::lround(kWinW * s);
    const int w = std::min(winW, (int)std::lround(sw_.x * s));
    const int h = (int)std::lround(sh_.x * s);
    const int left = (winW - w) / 2;
    // +1 px of slack on the sides/bottom so DIP->pixel rounding never shaves the pill's border
    // while the launcher is up the window reaches a little past the pill on the sides and below, so its underglow can spill out
    const int gm = launchA_ > 0.004f ? (int)std::lround(30.f * s) : 0, gb = launchA_ > 0.004f ? (int)std::lround(46.f * s) : 0;
    const int winH = (int)std::lround(kWinH * s);
    const RECT r{std::max(0, left - 1 - gm), 0, std::min(winW, left + w + 1 + gm), std::min(winH, h + 1 + gb)};
    if (r.left == rgn_.left && r.right == rgn_.right && r.bottom == rgn_.bottom) return;  // (also covers the glow margin: it is part of r)
    rgn_ = r;
    if (HRGN hr = CreateRectRgn(r.left, r.top, r.right, r.bottom))
        SetWindowRgn(hwnd_, hr, FALSE);  // the system owns the region from here on
}

void NotchWindow::RenderNow() {
    if (dormant_ || !hwnd_) return;
    UpdateRegion();
    if (!rend_.Valid() && !rend_.Init(hwnd_, dpi_)) return;
    rend_.SetOpacity(sop_.x);
    if (expanded_ && slideIndex_ >= 0 && slideIndex_ < (int)slideIds_.size() && slideIds_[slideIndex_] == L"controls") RefreshCtrl(false);  // (the slide is on screen or sliding in)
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
    if (taskbarMsg_ && m == taskbarMsg_) { trayAdded_ = false; AddTray(); return 0; }  // Explorer restarted: the icon is gone
    // File Dock backend: worker-thread results, clipboard updates and its own timers.
    if (m == WM_CLIPBOARDUPDATE || m == WM_SHELF_ZIPDONE || m == WM_SHELF_SNIPFILE || m == WM_SHELF_CLIPIMG ||
        (m == WM_TIMER && w >= 100)) {
        const uint32_t before = shelf_.ClipEvents();
        const bool handled = shelf_.HandleMessage(m, w, l);
        if (m == WM_CLIPBOARDUPDATE || m == WM_SHELF_CLIPIMG) CheckCopyToast(before);
        if (handled) return 0;
    }
    switch (m) {
        case WM_NCHITTEST: {
            if (clickThrough_) return HTTRANSPARENT;
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd_, &p);
            return PointInPill(p) ? HTCLIENT : HTTRANSPARENT;
        }
        case WM_HOTKEY:
            if (w == kHotkeyClipboard) OnClipHotkey();
            else if (w == kHotkeyLyrics) {
                if (!dormant_) {
                    ToggleLyrics();
                    ShowToast(lyricsOn_ ? L"Lyrics on" : L"Lyrics off", IconKind::Lyrics, false, 1.4f);
                }
            }
            else if (w == kHotkeyLauncher) { if (launchOpen_) CloseLauncher(false); else OpenLauncher(); }
            else if (w == kHotkeyMic) { MicToggleMute(); PollMic(); }
            else if (w == kHotkeyHide) SetUserHidden(!userHidden_);  // works while hidden too: the hotkey is registered either way
            return 0;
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
            if (microNow_ || microGrown_ || microDwell_) {  // off the sliver: back to thin
                KillTimer(hwnd_, IDT_MICRO);
                microDwell_ = false;
                if (microGrown_) { microGrown_ = false; Retarget(); }
            }
            if (hoverArmed_) {
                KillTimer(hwnd_, IDT_HOVER_IN);
                hoverArmed_ = false;
            }
            if (ClearHover()) Invalidate();
            if (expanded_ && !pressing_ && !dragActive_ && pressTile_ < 0) ArmCollapse();
            return 0;
        case WM_SYSCOMMAND:
            if ((w & 0xFFF0) == SC_CLOSE) {  // Alt+F4 on the notch: close the open notch, never quit (Quit is in the tray / right-click menu)
                if (launchOpen_ || editMode_ == 4) CloseLauncher(true);
                else if (expanded_) Collapse();
                return 0;
            }
            return DefWindowProcW(hwnd_, m, w, l);
        case WM_CLOSE:
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            // In a browser (or video) the idle notch is meant to be see-through. If Windows still delivered a click to us, hand
            // it to whatever is underneath: open a click-through hole, replay the press, close the hole once the button is up.
            if (clickThrough_ && !expanded_) {
                HRGN hole = CreateRectRgn(0, 0, 0, 0);
                SetWindowRgn(hwnd_, hole, FALSE);  // the system owns the region now
                INPUT in{};
                in.type = INPUT_MOUSE;
                in.mi.dwFlags = m == WM_LBUTTONDOWN ? MOUSEEVENTF_LEFTDOWN : m == WM_RBUTTONDOWN ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_MIDDLEDOWN;
                SendInput(1, &in, sizeof(INPUT));
                passThru_ = true;
                SetTimer(hwnd_, IDT_PASSTHRU, 40, nullptr);
                return 0;
            }
            if (m != WM_LBUTTONDOWN) return DefWindowProcW(hwnd_, m, w, l);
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
            pressLn_ = -1;
            marquee_ = false;
            if (pressing_) {
                pressing_ = false;
                pull_ = 0.f;
                UpdateClickThrough();
                Retarget();
            }
            return 0;
        case WM_RBUTTONUP:
            if (expanded_ && notifOpen_ && !editMode_) {  // a row in the notification list: per-app rules
                const int row = NotifRowAt(GET_X_LPARAM(l), GET_Y_LPARAM(l));
                if (row >= 0) { ShowNotifMenu((int)nrows_[(size_t)row].ni); return 0; }
            }
            if (!expanded_ && !notifs_.empty() && ChipHit(GET_X_LPARAM(l), GET_Y_LPARAM(l))) {  // the banner card: the same menu
                ShowNotifMenu((int)notifs_.size() - 1);
                return 0;
            }
            if (editMode_ == 4) {  // the launcher: a menu for the row under the cursor
                const int hit = LauncherHit(GET_X_LPARAM(l), GET_Y_LPARAM(l));
                if (hit >= 0) LauncherRowMenu(hit);
                return 0;
            }
            if (!editMode_) {
                const DockHit h = expanded_ && !notifOpen_ ? HitDock(GET_X_LPARAM(l), GET_Y_LPARAM(l)) : DockHit{};
                if (h.clip >= 0) ShowClipMenu(h.clip);
                else if (h.tile >= 0) ShowTileMenu(h.tile);
                else ShowContextMenu();
            }
            return 0;
        case WM_CHAR:
            if (editMode_) { OnChar((wchar_t)w); return 0; }
            break;
        case WM_KEYDOWN:
            if (editMode_) { OnKeyDown(w); return 0; }
            if (w == VK_ESCAPE && clipOpen_) { CloseClipPanel(); return 0; }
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
                case IDT_CLOCK:
                    UpdateClock(true);
                    break;
                case IDT_UPDATE: {
                    KillTimer(hwnd_, IDT_UPDATE);
                    const int today = (int)(time(nullptr) / 86400);
                    if (cfg_.updateCheck && today - cfg_.lastUpdateDay >= 7) UpdateCheckAsync(hwnd_, WM_UPDATE);  // at most once a week
                    break;
                }
                case IDT_DND:
                    ClearDnd();
                    break;
                case IDT_MIC:
                    PollMic();
                    break;
                case IDT_TIMER:
                    TmTick();
                    break;
                case IDT_PASTE: {
                    KillTimer(hwnd_, IDT_PASTE);
                    if (!pastePending_) break;
                    pastePending_ = false;
                    INPUT in[4]{};
                    in[0].type = in[1].type = in[2].type = in[3].type = INPUT_KEYBOARD;
                    in[0].ki.wVk = VK_CONTROL;
                    in[1].ki.wVk = 'V';
                    in[2].ki.wVk = 'V';
                    in[2].ki.dwFlags = KEYEVENTF_KEYUP;
                    in[3].ki.wVk = VK_CONTROL;
                    in[3].ki.dwFlags = KEYEVENTF_KEYUP;
                    SendInput(4, in, sizeof(INPUT));
                    break;
                }
                case IDT_PLHOLD:
                    FlushHeldPL();
                    break;
                case IDT_CTRL:
                    if (!(expanded_ && slideIndex_ >= 0 && slideIndex_ < (int)slideIds_.size() && slideIds_[slideIndex_] == L"controls")) {
                        KillTimer(hwnd_, IDT_CTRL);  // left the slide: stop looking
                        ctrlTimer_ = false;
                        ctrlPanel_ = false;
                        ctrlConfirm_ = -1;
                        StartAnim();
                    } else RefreshCtrl(true);
                    break;
                case IDT_NOTIFRESTART:
                    KillTimer(hwnd_, IDT_NOTIFRESTART);
                    if (cfg_.notifListen) {
                        const auto st = notifListener_.GetState();
                        if (st == NotifListener::State::On || st == NotifListener::State::Failed) notifListener_.Restart();
                    }
                    break;
                case IDT_LAUNCHCONF:
                    KillTimer(hwnd_, IDT_LAUNCHCONF);
                    launchConfirm_ = -1;
                    Invalidate();
                    break;
                case IDT_VINYL: {
                    if (!MusicIdle()) { UpdateVinylTimer(); break; }
                    {   // the record spins up when playing and winds down on pause; the bars and glow fade with it
                        const float now = NowSec(), dt = std::clamp(now - lastVinylT_, 0.001f, 0.1f);
                        lastVinylT_ = now;
                        vinylVel_ += ((mi_.playing ? 200.f : 0.f) - vinylVel_) * (1.f - std::exp(-dt / (mi_.playing ? 0.35f : 0.65f)));
                        vinylAngle_ = std::fmod(vinylAngle_ + vinylVel_ * dt, 360.f);
                        playA_ += ((mi_.playing ? 1.f : 0.f) - playA_) * (1.f - std::exp(-dt / 0.4f));
                        if (!mi_.playing && vinylVel_ < 1.f && playA_ < 0.01f) { vinylVel_ = 0.f; playA_ = 0.f; UpdateVinylTimer(); Invalidate(); StartAnim(); break; }
                    }
                    if (++meterTicks_ >= 90 && !meter_.Ok()) { meterTicks_ = 0; meter_.Open(mi_.srcApp); }  // the app's session may appear later
                    if (lyricsOn_) UpdateLyricsIdx();
                    const float pk = meter_.Ok() ? meter_.Peak() : 0.f;
                    level_ = pk > level_ ? pk : level_ * 0.82f;  // quick attack, soft release
                    Invalidate();
                    StartAnim();
                    break;
                }
                case IDT_MEDIASTALE:
                    KillTimer(hwnd_, IDT_MEDIASTALE);
                    if (mi_.active && !AnyPlaying()) { mediaStale_ = true; lyricsOpen_ = false; Retarget(); Invalidate(); StartAnim(); }
                    break;
                case IDT_MEDIA:
                    UpdateLyricsIdx();
                    Invalidate();
                    StartAnim();
                    break;
                case IDT_TOAST:
                    KillTimer(hwnd_, IDT_TOAST);
                    SyncBanner();
                    StartAnim();
                    break;
                case IDT_MINI:
                    KillTimer(hwnd_, IDT_MINI);
                    Retarget();
                    StartAnim();
                    break;
                case IDT_CHIP:
                    KillTimer(hwnd_, IDT_CHIP);
                    StartAnim();
                    break;
                case IDT_MICRO:
                    KillTimer(hwnd_, IDT_MICRO);
                    microDwell_ = false;
                    if (microNow_ && !expanded_ && CursorOverPill()) {
                        if (cfg_.expandOnHover) Expand();
                        else { microGrown_ = true; Retarget(); }  // swells a little: the next click opens it
                    }
                    break;
                case IDT_PASSTHRU:
                    if (!((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000)) {
                        KillTimer(hwnd_, IDT_PASSTHRU);
                        passThru_ = false;
                        rgn_ = RECT{-1, -1, -1, -1};  // the pill-shaped region goes back on (never "no region": that is the whole invisible window)
                        UpdateRegion();
                        Invalidate();
                    }
                    break;
                case IDT_HOVER_OUT:
                    KillTimer(hwnd_, IDT_HOVER_OUT);
                    if (expanded_ && !dragActive_ && !pressing_ && !editMode_ && !draggingOut_ && !menuOpen_ && pressTile_ < 0) Collapse();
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
        case WM_TRAY:
            OnTray(w, l);
            return 0;
        case WM_MEDIA:
            OnMediaChanged();
            return 0;
        case WM_FILEHITS: {
            std::wstring forQ;
            std::vector<FileHit> hits;
            if (fileSearch_.Take(forQ, hits)) { fileHits_ = std::move(hits); fileHitsFor_ = forQ; }
            if (launchOpen_) LauncherQuery(false);
            return 0;
        }
        case WM_QUIT_APP: PostQuitMessage(0); return 0;
        case WM_UPDATE: {
            std::unique_ptr<std::wstring> tag((std::wstring*)l);
            if (w == 1 && tag && !tag->empty()) {
                cfg_.lastUpdateDay = (int)(time(nullptr) / 86400);
                cfg_.updateSeen = *tag;
                cfg_.Save();
                if (IsNewerVersion(*tag)) ShowToast(L"mydock " + *tag + L" is available (tray menu: Download)", IconKind::Tray, false, 5.f);
            }
            return 0;
        }
        case WM_CURRENCY: {
            std::unique_ptr<std::wstring> msg((std::wstring*)l);
            if (w == 1 && msg) {
                shelf_.SetClipboardText(*msg);
                ShowToast(*msg + L"   (copied)", IconKind::Clock, false, 4.f);
            } else
                ShowToast(msg ? *msg : std::wstring(L"Could not get the rate"), IconKind::Clock, true, 3.5f);
            return 0;
        }
        case WM_CONVERT: {
            std::unique_ptr<std::wstring> msg((std::wstring*)l);
            if ((w & 1) && msg) {
                const size_t sl = msg->find_last_of(L'\\');
                const std::wstring nm = sl == std::wstring::npos ? *msg : msg->substr(sl + 1);
                if (w & 2) {  // converted from the shelf: the result joins the shelf
                    shelf_.Add({*msg});
                    ShowToast(L"Added " + nm + L" to the shelf", IconKind::Tray, false, 3.f);
                    Invalidate();
                } else {
                    ShowToast(L"Saved " + nm, IconKind::Tray, false, 3.f);
                    ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + *msg + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
                }
            } else
                ShowToast(L"Could not convert: " + (msg ? *msg : std::wstring(L"unknown error")), IconKind::Tray, true, 4.f);
            return 0;
        }
        case WM_BRIGHT: {
            const int v = (int)w - 1;
            if (v >= 0) {
                if (!ctrlBrDrag_) ctrlBright_ = (float)v / 100.f;
            } else {
                ctrlBright_ = -1.f;
                brightNone_ = true;  // a desktop or an external screen: the strip shows CPU / RAM instead, and we stop asking
            }
            Invalidate();
            return 0;
        }
        case WM_RADIO: {
            const int kind = (int)(w & 0xF);
            const bool switched = (w & 0x10) != 0;
            const int st = (int)l;
            radioBusy_ = false;
            if (kind == 2) {
                radioAir_ = st;
                if (switched) {
                    if (st == 1 || st == 0) ShowToast(st == 1 ? L"Airplane mode on" : L"Airplane mode off", IconKind::Airplane, false, 1.6f);
                    else { ShellExecuteW(nullptr, L"open", L"ms-settings:network-airplanemode", nullptr, nullptr, SW_SHOWNORMAL); Collapse(); }
                }
                StartAnim();
                Invalidate();
                return 0;
            }
            if (kind == 3) {
                radioHot_ = st;
                if (switched) {
                    if (st == 1 || st == 0) ShowToast(st == 1 ? L"Mobile hotspot on" : L"Mobile hotspot off", IconKind::Hotspot, false, 1.8f);
                    else { ShellExecuteW(nullptr, L"open", L"ms-settings:network-mobilehotspot", nullptr, nullptr, SW_SHOWNORMAL); Collapse(); }
                }
                StartAnim();
                Invalidate();
                return 0;
            }
            (kind == 0 ? radioWifi_ : radioBt_) = st;
            const wchar_t* nm = kind == 0 ? L"Wi-Fi" : L"Bluetooth";
            if (switched) {
                if (st == 0 || st == 1) ShowToast(std::wstring(nm) + (st == 1 ? L" on" : L" off"), kind == 0 ? IconKind::Wifi : IconKind::Bluetooth, false, 1.6f);
                else {  // this PC will not let us: the Windows page does it
                    ShellExecuteW(nullptr, L"open", kind == 0 ? L"ms-settings:network-wifi" : L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
                    Collapse();
                }
            }
            StartAnim();
            Invalidate();
            return 0;
        }
        case WM_RELOAD_CONFIG: {
            Config n;
            if (n.Load()) {
                cfg_.notifPreview = n.notifPreview;
                cfg_.expandOnHover = n.expandOnHover;
                cfg_.hoverDelayMs = n.hoverDelayMs;
                if (!cfg_.expandOnHover && hoverArmed_) { KillTimer(hwnd_, IDT_HOVER_IN); hoverArmed_ = false; }
                cfg_.phoneLinkQuiet = n.phoneLinkQuiet;
                cfg_.mediaStaleMin = n.mediaStaleMin;
                cfg_.notifRules = n.notifRules;
                cfg_.gameBoost = n.gameBoost;
                cfg_.clock24h = n.clock24h;
                cfg_.idleClock = n.idleClock;
                cfg_.launcherPins = n.launcherPins;
                if (n.launcherHotkey != cfg_.launcherHotkey || n.micMuteHotkey != cfg_.micMuteHotkey || n.hideHotkey != cfg_.hideHotkey ||
                    n.lyricsHotkey != cfg_.lyricsHotkey || n.clipboardHotkey != cfg_.clipboardHotkey) {
                    cfg_.launcherHotkey = n.launcherHotkey; cfg_.micMuteHotkey = n.micMuteHotkey; cfg_.hideHotkey = n.hideHotkey;
                    cfg_.lyricsHotkey = n.lyricsHotkey; cfg_.clipboardHotkey = n.clipboardHotkey;
                    ApplyHotkey();
                }
                if (n.slides.size() == cfg_.slides.size()) {  // slide order / on-off from the settings app
                    bool same = true;
                    for (size_t i = 0; i < n.slides.size(); ++i)
                        if (n.slides[i].id != cfg_.slides[i].id || n.slides[i].enabled != cfg_.slides[i].enabled) same = false;
                    if (!same) { cfg_.slides = n.slides; RebuildSlides(); }
                }
                cfg_.searchFolders = n.searchFolders;
                fileSearch_.SetFolders(cfg_.EffectiveSearchFolders());
                if (n.notifListen != cfg_.notifListen) {
                    cfg_.notifListen = n.notifListen;
                    if (cfg_.notifListen) notifListener_.Start(hwnd_, WM_NOTIF);
                    else notifListener_.Stop();
                }
                Retarget();
                Invalidate();
            }
            return 0;
        }
        case WM_ICONREADY: {
            std::unique_ptr<IconDone> d(reinterpret_cast<IconDone*>(l));
            if (!d) return 0;
            AppIconRef r{0, nullptr};
            if (d->ok) {
                r.key = nextIconKey_++;
                r.px = std::make_shared<const std::vector<uint32_t>>(std::move(d->px));
            }
            appIcons_[d->target] = r;
            bool any = false;
            for (size_t i = 0; i < launchRows_.size() && i < launchItems_.size(); ++i)
                if ((launchItems_[i].kind == LKind::App ? launchItems_[i].target : launchItems_[i].kind == LKind::File ? L"T|" + launchItems_[i].target : std::wstring()) == d->target &&
                    !launchRows_[i].icon.iconKey) {
                    launchRows_[i].icon.target = d->target;
                    launchRows_[i].icon.iconKey = r.key;
                    launchRows_[i].icon.icon = r.px;
                    any = true;
                }
            if (any && launchA_ > 0.004f) Invalidate();
            return 0;
        }
        case WM_LAUNCHIDX:
            if (launchOpen_) LauncherQuery(false);
            return 0;
        case WM_NOTIF:
            OnListenedNotif(std::unique_ptr<NotifMsg>(reinterpret_cast<NotifMsg*>(l)));
            return 0;
        case WM_LYRICS: {
            std::unique_ptr<LyricsResult> r(reinterpret_cast<LyricsResult*>(l));
            if (r && r->gen == lyrGen_) {  // a stale answer for a track we've moved on from is dropped
                lyrState_ = r->state;
                lyrLines_ = std::move(r->lines);
                Retarget();  // the idle pill widens for the lines (or not)
                UpdateLyricsIdx();
                lyrScroll_ = (float)lyrIdx_;
                Invalidate();
                StartAnim();
            }
            return 0;
        }
        case WM_POWERBROADCAST:
            if (w == PBT_APMPOWERSTATUSCHANGE || w == PBT_APMRESUMEAUTOMATIC) OnPower();
            if (w == PBT_APMRESUMEAUTOMATIC && cfg_.notifListen) SetTimer(hwnd_, IDT_NOTIFRESTART, 6000, nullptr);  // the notification subscription can go stale in sleep
            return TRUE;
        case WM_TIMECHANGE:  // clock set, time zone, wake from sleep: show the right time and re-aim the timer
            UpdateClock(false);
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
