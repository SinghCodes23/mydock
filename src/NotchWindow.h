#pragma once
#include <windows.h>

#include <cmath>
#include <string>
#include <unordered_set>
#include <vector>

#include <atomic>
#include <memory>
#include <thread>
#include <unordered_map>

#include "Config.h"
#include "DropTarget.h"
#include "FileShelf.h"
#include "AppVolume.h"
#include "Icons.h"
#include "Lyrics.h"
#include "MediaSession.h"
#include "NotchRender.h"
#include "Types.h"

namespace mydock {

// Damped spring. Step() returns true while still moving; once it settles it snaps exactly to
// the target so the render loop can stop completely.
struct Spring {
    float x = 0, v = 0, t = 0;
    float k = 420.f;   // stiffness
    float z = 0.78f;   // damping ratio (<1 = slight overshoot)

    bool Settled() const { return x == t && v == 0.f; }
    void Snap() { x = t; v = 0.f; }
    bool Step(float dt);
};

class NotchWindow final : public IDropSink {
public:
    NotchWindow() = default;
    ~NotchWindow() { Destroy(); }
    NotchWindow(const NotchWindow&) = delete;
    NotchWindow& operator=(const NotchWindow&) = delete;

    bool Create(HINSTANCE hi, const Config& cfg);
    void Destroy();

    void ApplyConfig(const Config& cfg);
    void ApplyGuard(const GuardState& gs);

    // Hooks for later phases (idle-state decorations).
    void SetMic(MicState m);
    // timer / stopwatch (the "clock" slide)
    int tmMode_ = 0;                 // 0 timer, 1 stopwatch
    bool tmRunning_ = false, tmStarted_ = false;
    int64_t tmTotalMs_ = 10 * 60000, tmRemainMs_ = 10 * 60000, tmEndTick_ = 0, tmBaseMs_ = 0, tmStartTick_ = 0;
    float tmDoneT_ = -10.f;
    bool tmAlert_ = false;           // finished and not yet dismissed: the idle pill shows the overtime
    int64_t tmDoneTick_ = 0;
    void TmDismiss();
    bool TmIdleHit(int x, int y) const;
    void TmCommitEdit();
    std::wstring TmEditText() const;
    int64_t TmValueMs() const;
    void TmToggle();
    void TmReset();
    void TmTick();
    int TmHit(int x, int y) const;
    bool TimerSlideShown() const;
    void PollMic();
    bool MicDotHit(int x, int y) const;
    void SetTimerText(const std::wstring& t);

    HWND Hwnd() const { return hwnd_; }

    // IDropSink
    void OnDragFiles(int count) override;
    void OnDragMove(POINT screen) override;
    void OnDragEnter() override;
    void OnDragLeave() override;
    void OnDrop(std::vector<std::wstring>&& paths) override;
    bool AcceptsDrop() const override;

private:
    struct DockHit {
        DockBtn btn = DockBtn::None;
        int tile = -1;      // absolute item index
        bool close = false;
        int clip = -1;
        bool clipPin = false;  // the pin button of that clipboard row
        bool area = false;  // empty space inside the tile area (starts a marquee selection)
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT m, WPARAM w, LPARAM l);

    // geometry / placement
    void ResolveMonitor();
    void Reposition();
    float IdleWidth() const;
    bool CursorOverPill() const;
    bool PointInPill(POINT clientPt) const;

    // state machine
    // The clipboard slide: [Clipboard] [Split] [Shelf] views, left of Music.
    int ClipSlide() const;       // index of the clipboard slide, -1 when absent
    bool HomeIdle() const;
    float ExpandedW() const;
    float ExpandedH() const;
    int HomeSlide() const;       // the slide the notch opens on (first one that is not the clipboard)
    bool OnClipSlide() const { return ClipSlide() >= 0 && slideIndex_ == ClipSlide(); }
    void GoTo(int slide, int view);
    void Navigate(int step);     // +1 = towards the right (Music), -1 = towards the left
    int TilesVisible() const;    // shelf tiles that fit at the target view
    float ShelfMaxPx(int view) const;  // furthest the shelf can scroll at that view, DIPs
    bool StepScroll(float dt);
    bool ScrollBusy() const { return scrollSnapPending_ || std::fabs(shelfPosT_ - shelfPos_) > 0.3f || std::fabs(clipPosT_ - clipPos_) > 0.3f; }
    float ClipMaxPx() const;   // furthest the clipboard list can scroll, DIPs
    void ClampClip();
    void PasteClip(size_t i);
    void ApplyHotkey();
    void OnClipHotkey();
    bool BannerWanted() const;
    bool BannerClickable() const;   // the widened pill can be clicked to open the source app
    bool ChipWanted() const;
    bool ChipHit(int x, int y) const;
    bool IsTouchpad(int delta) const;
    void SyncBanner();           // widens / narrows the idle pill when the preview should show / go
    int NavIconAt(int x, int y) const;  // slide index of the nav icon under the cursor, or -1
    float HintAlpha() const;
    bool HintBusy() const;
    void ShowHint();
    void ArmHoverIfOver();       // a cursor resting on the pill produces no mouse move: start the hover timer ourselves
    void PumpMain();             // frame pump thread: wakes the UI once per display refresh while animating
    void EnsurePump();
    void StopPump();
    bool InputDockReady() const; // clipboard slide visible, fully open and settled: buttons may be hit
    void Expand();
    void Collapse();
    void Retarget();
    float TargetOpacity() const;
    void UpdateClickThrough();
    void UpdateStrip();
    void EnterDormant();
    void ExitDormant();
    void OnStripEvent(StripEvent e);
    void RebuildSlides();
    void ArmCollapse();

    // input
    void OnMouseMove(int x, int y, WPARAM keys);
    void OnLButtonDown(int x, int y);
    void OnLButtonDblClk(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnWheel(int delta, bool horizontal, bool shift);
    void UpdateHover(int x, int y);
    bool ClearHover();
    DockHit HitDock(int x, int y) const;
    void OnDockButton(DockBtn b);
    void AfterRemove();
    void ClampScroll();
    bool ToPillLocal(int x, int y, float& xl, float& yl) const;
    std::vector<uint32_t> SelectedIds() const;  // in item order
    void PruneSelection();
    void UpdateMarquee(int x, int y);
    struct MenuEntry {
        UINT id = 0;
        std::wstring text;
        bool checked = false;
        bool enabled = true;
        bool sep = false;
    };
    UINT RunMenu(const std::vector<MenuEntry>& entries);  // black owner-drawn popup at the cursor; 0 = dismissed
    void ShowContextMenu();
    void ShowClipMenu(int clipIdx);
    void ShowTileMenu(int tileIdx);

    // notification visuals (the real source arrives in Phase 4; the right-click menu can test them)
    void NotifyArrived();
    void MarkNotifsRead();
    void ClearNotifs();
    float NotifAge() const;     // seconds since the last arrival
    bool NotifDnd() const { return userDnd_ || guard_.dnd; }
    float GlowTarget() const;
    float BellSwing() const;
    bool NotifBusy() const;
    bool StepNotif(float dt);
    void AddNotification(const std::wstring& app, const std::wstring& title, const std::wstring& target);
    void ActivateNotif(size_t index);   // opens the source app, marks that one read
    int NotifRowAt(int x, int y) const; // index into notifs_ of the row under the cursor, or -1
    float BannerAlpha() const;
    // ---- pill states (Phase 2.3)
    void UpdateClock(bool animate);
    bool ClockBusy() const;
    void AddTray();
    void RemoveTray();
    void OnTray(WPARAM w, LPARAM l);
    void SetUserHidden(bool hide);
    void SetDnd(unsigned long long ms);  // 0 = until turned off
    void ClearDnd();
    std::wstring clockText_, clockPrev_, dateText_;
    float clockT0_ = -10.f;
    // toasts: a short line in the widened idle pill (copied, battery); and the fullscreen mini pill
    std::wstring toastText_, toastSub_;
    int toastKind_ = 0;
    IconKind toastIcon_ = IconKind::Copy;
    bool toastWarn_ = false;
    float toastT0_ = -100.f, toastDur_ = 2.2f;
    bool toastWide_ = false;
    uint32_t seenClipEvents_ = 0;
    bool batInit_ = false, batAc_ = false, batWarn20_ = false, batWarn10_ = false, batFullShown_ = false;
    int batPct_ = -1;
    void ShowToast(const std::wstring& text, IconKind icon, bool warn, float dur);
    bool ToastWanted() const;
    float ToastAlpha() const;
    // now playing
    MediaSession media_;
    MediaInfo mi_;
    bool mediaTimer_ = false;
    // lyrics panel (opens to the right of the player)
    // idle music pill: record spin + level bars tick at ~30 fps, and only while that pill is on screen
    AppMeter meter_;
    bool vinylTimer_ = false;
    float level_ = 0.f;
    int meterTicks_ = 0;
    void UpdateVinylTimer();
    float vinylVel_ = 0.f, vinylAngle_ = 0.f, lastVinylT_ = 0.f, playA_ = 0.f;  // the record spins up and winds down
    bool lyricsOn_ = false;     // the lyrics button's state; it survives collapsing (the idle pill then shows the lines)
    bool hideHotkeyOn_ = false, lyricsHotkeyOn_ = false;
    float artSwapT_ = -10.f;         // when the record last swapped its label mid-spin
    std::wstring idleLyric_, idleLyricPrev_;
    float lyrChangeT_ = -10.f;
    std::wstring trkPrevTitle_, trkPrevArtist_;
    float trackT_ = -10.f;              // when the track last changed (needle drop)
    float lyrIdleW_ = 320.f;            // idle pill width that fits the current lyric line
    void FitIdleLyricWidth();
    float accCur_[3] = {0.f, 0.f, 0.f}, accA_ = 0.f;  // eased album colour
    bool mediaStale_ = false;   // paused for 30 minutes: the Music slide goes back to the clock
    void SyncLyricsOpen();
    bool LyricsIdleWide() const { return lyricsOn_ && lyrState_ == LyricsState::Ready; }
    bool AccentBusy() const;
    bool lyricsOpen_ = false;
    float lyrAnim_ = 0.f, lyrScroll_ = 0.f;
    int lyrIdx_ = -1;
    LyricsState lyrState_ = LyricsState::None;
    std::vector<LyricLine> lyrLines_;
    uint64_t lyrGen_ = 0;
    std::wstring lyrKey_;   // "artist|title" the current lyrics belong to
    UINT mediaTimerMs_ = 0;
    void ToggleLyrics();
    void RequestLyrics();
    void UpdateLyricsIdx();
    bool volOpen_ = false, volDrag_ = false;  // the volume slider over the control row
    float volPreMute_ = 0.5f;                  // volume to come back to when unmuting
    void ToggleMute();
    float volAnim_ = 0.f, volume_ = -1.f;      // volume_: 0..1 of the playing app, -1 unknown
    int64_t volSetMs_ = 0;
    void RefreshVolume();
    void ToggleVolume();
    void SetVolumeAt(int x);
    bool seekDrag_ = false;     // dragging the progress bar
    int64_t seekPosMs_ = 0;
    void SeekTo(int x);         // while dragging: follow the cursor
    void EndSeek(bool commit);
    bool MediaActive() const { return mi_.active && !mi_.title.empty() && !mediaStale_; }
    bool MusicIdle() const;
    int64_t MediaPosMs() const;
    int MediaHit(int x, int y, float* frac) const;  // 1 prev, 2 play/pause, 3 next, 4 seek bar (frac), 0 none
    void OnMediaChanged();
    void UpdateMediaTimer();
    bool MiniWanted() const;
    bool MiniShown() const { return MiniWanted() || miniHold_; }  // stays through the fade-out so the pill doesn't pop back to full width
    bool miniHold_ = false;    // fullscreen video: a tiny pill with a swinging bell for a new notification
    void OnPower();
    void CheckCopyToast(uint32_t before);
    UINT taskbarMsg_ = 0;
    HICON trayIconH_ = nullptr;
    bool trayAdded_ = false;
    bool hiding_ = false;               // fading out before the user-hide takes effect
    bool userHidden_ = false;           // "Hide for now": the notch stays away until shown from the tray icon
    unsigned long long dndEndFt_ = 0;   // FILETIME when a timed Do Not Disturb ends (0 = none)
    void OpenClipPanel();    // the clipboard: a panel over the shelf slide, opened from the top-left icon
    void CloseClipPanel();
    void OpenNotifList();
    void CloseNotifList();   // marks everything read
    bool BellHit(int x, int y) const;
    bool ClearHit(int x, int y) const;
    float NotifMaxScroll() const;

    // File Dock actions
    void StartDragOut(int itemIndex);
    void BeginEdit(int mode, const std::wstring& text, uint32_t itemId);
    void EndEdit(bool commit);
    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);
    void OnShelfChanged(bool added);

    // animation / drawing
    void StartAnim();
    void OnAnimTick();
    void RenderNow();
    void UpdateRegion();
    void Invalidate() { if (!animating_) RenderNow(); }
    Scene BuildScene() const;

    HINSTANCE hi_ = nullptr;
    HWND hwnd_ = nullptr;
    Config cfg_;
    GuardState guard_;
    Renderer rend_;
    EdgeStrip strip_;
    FileShelf shelf_;

    int dpi_ = 96;
    int appliedDpi_ = 0;
    RECT monRc_{};
    RECT rgn_{-1, -1, -1, -1};  // last window region applied (pill rect, client px)

    Spring sw_, sh_, sop_, sslide_, sview_, sext_;  // sext_: extra idle width while a notification preview shows  // sview_: 0 clipboard, 1 split, 2 shelf

    // drop box look: cursor, file count, eased "hot" value, ripples and landing tiles
    struct DropRipple { float x, y; LARGE_INTEGER t0; };
    struct TileLand { uint32_t id; Spring sp; };
    int dragCount_ = 0;
    float dragCx_ = -1.f, dragCy_ = -1.f;  // pill-local DIPs, -1 = unknown
    float dragAnim_ = 0.f;
    std::vector<DropRipple> ripples_;
    std::vector<TileLand> lands_;
    bool StepDrop(float dt);
    bool DropBusy() const;
    static float NowSec();

    // notifications
    struct AppIconRef { uint32_t key; std::shared_ptr<const std::vector<uint32_t>> px; };
    std::unordered_map<std::wstring, AppIconRef> appIcons_;  // by target
    uint32_t nextIconKey_ = 1;
    std::vector<NotifLine> notifs_;   // oldest first
    bool clipOpen_ = false;
    float clipOpenAnim_ = 0.f;
    bool notifOpen_ = false;
    float notifOpenAnim_ = 0.f;
    float notifScroll_ = 0.f;         // rows
    float notifScrollT_ = 0.f;
    int unread_ = 0;
    bool notifHist_ = false;    // the list has items (unread or read)
    bool userDnd_ = false;      // Do Not Disturb toggled by the user
    LARGE_INTEGER notifT0_{};   // QPC time of the last arrival (0 = none yet)
    float glow_ = 0.f;          // smoothed corner-glow strength
    bool animating_ = false;
    LARGE_INTEGER lastTick_{};

    bool expanded_ = false;
    bool dragActive_ = false;   // a file is being dragged INTO mydock
    bool draggingOut_ = false;  // a staged file is being dragged OUT of mydock
    bool dormant_ = false;
    bool clickThrough_ = false;
    bool tracking_ = false;
    bool hoverArmed_ = false;
    float hoverArmT_ = 0.f;  // when the hover timer was armed: an old flag is treated as stale

    // rubber-band pull
    bool pressing_ = false;
    bool pulled_ = false;
    int pressY_ = 0;
    float pull_ = 0.f;

    // slides
    std::vector<std::wstring> slideIds_, slideTitles_;
    int slideIndex_ = 0;
    int wheelAccum_ = 0;

    // File Dock UI state
    int view_ = 2;             // target view on the clipboard slide: 0 clipboard, 1 split, 2 shelf
    bool shelfPriority_ = false;  // files were just staged: the notch opens on the shelf until the user swipes out
    int dragFromSlide_ = -1;   // slide to return to when a drag leaves without dropping
    float expandT0_ = -10.f;  // when the notch last started to open
    float clipPos_ = 0.f, clipPosT_ = 0.f;  // clipboard list scroll (DIPs), smooth
    bool flashPasted_ = false;
    bool hoverClipPin_ = false;
    bool hotkeyOn_ = false;
    float shelfPos_ = 0.f;     // shelf scroll offset, DIPs (smooth, not tile by tile)
    float shelfPosT_ = 0.f;
    // touchpad gesture state: one swipe = one step (the rest of it and its inertia tail are swallowed)
    float gTail_ = -1.f, gT0_ = 0.f, gAccum_ = 0.f, gSpeed_ = 0.f, mouseStepT_ = -1.f, lastStepT_ = -1.f;
    int gMode_ = 0;            // 0 undecided, 2 stepped (swallow the rest of the swipe)
    float scrollInputT_ = -1.f;   // last time the shelf scroll was driven by the user
    bool scrollSnapPending_ = false;  // after the glide the shelf eases onto the nearest tile edge
    bool bannerWide_ = false;
    bool hoverDeferred_ = false;
    float chipA_ = 0.f, chipT0_ = -10.f;   // the logo chip beside the bell while the notch is open
    bool chipHover_ = false;
    float gSign_ = 0.f;
    float gEma_ = 0.f;                      // recent swipe magnitude, to tell a fresh push from the fading tail
    float hintT0_ = -10.f;
    bool hoverHint_ = false;
    // frame pump + FPS readout
    std::thread pump_;
    HANDLE pumpWake_ = nullptr;
    std::atomic<bool> pumpRun_{false}, pumpQuit_{false}, framePending_{false};
    bool showFps_ = false;
    mutable int dbgSrc_ = 0;      // last wheel message: device Windows reported, amount, axis and our verdict
    int dbgDelta_ = 0;
    bool dbgHoriz_ = false, dbgPad_ = false;
    float fps_ = 0.f;
    mutable std::wstring dbgText_;
    DockBtn hoverBtn_ = DockBtn::None;
    int hoverTile_ = -1;
    bool hoverClose_ = false;
    int hoverClip_ = -1;
    int flashClip_ = -1;
    int pressTile_ = -1;       // tile pressed, may turn into a drag-out
    POINT pressPt_{};
    // selection (item ids) and the click-and-hold rubber-band marquee
    std::unordered_set<uint32_t> sel_;
    bool selectMode_ = false;  // Select button: clicking tiles toggles them
    std::unordered_set<uint32_t> mqBase_;  // selection kept when Ctrl was held at the start
    bool marquee_ = false;
    float mqX0_ = 0, mqY0_ = 0, mqX1_ = 0, mqY1_ = 0;  // pill-local DIPs
    bool pressCtrl_ = false;
    bool pressWasSelected_ = false;

    // inline zip-name editor (0 none, 1 new zip, 2 rename existing zip)
    int editMode_ = 0;
    std::wstring editText_;
    int editCaret_ = 0;
    bool editSelAll_ = false;
    uint32_t editItemId_ = 0;
    HWND prevFg_ = nullptr;

    MicState mic_ = MicState::None;
    std::wstring timerText_;
};

}  // namespace mydock
