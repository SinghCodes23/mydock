#pragma once
// Pure Cairo + PangoCairo renderer for the mydock Linux notch pill, slides,
// launcher overlay, notification drawer, and vector icon set.

#include "core/FileShelf.hpp"
#include "core/LauncherCore.hpp"
#include "core/LyricsParser.hpp"
#include "core/SysInfo.hpp"
#include "core/TimerEngine.hpp"
#include "platform/MediaMpris.hpp"
#include "platform/NotifDbus.hpp"

#include <cairo.h>

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace mydock::linux_app {

enum class HitId : int {
    None = 0,
    Pill,
    SlideDot,
    UpdatePill,

    // Top bar
    NotifBell,
    DndToggle,
    SettingsBtn,
    NotifBack,

    // Music slide
    PlayPause,
    Prev,
    Next,
    SeekBar,
    Shuffle,
    Loop,
    LyricsToggle,
    RaisePlayer,
    CyclePlayer,

    // Clock / Focus slide
    ModeTimer,
    ModeStopwatch,
    ModeFocus,
    Preset5,
    Preset15,
    Preset25,
    AddMin,
    TimerRun,
    TimerReset,
    DismissAlert,

    // Files & Clipboard slide
    SubTabFiles,
    SubTabClips,
    ShelfItem,
    ShelfRemove,
    ShelfZip,
    ShelfClear,
    ClipItem,
    ClipPin,
    ClipDelete,
    ClipPause,
    ClipClear,

    // Control Center slide
    VolSlider,
    MuteToggle,
    MicToggle,
    BrightSlider,
    WifiToggle,
    BtToggle,
    LockBtn,

    // Notifications
    NotifCloseBanner,
    NotifDismiss,
    NotifClearAll,

    // Launcher
    LauncherRow
};

struct HitRect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    HitId id = HitId::None;
    uint32_t data = 0;

    bool Contains(double px, double py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

struct NotchViewState {
    double canvasW = 720.0;
    double canvasH = 340.0;
    double notchW = 220.0;
    double notchH = 34.0;
    double expand = 0.0;        // 0 = collapsed pill, 1 = expanded panel
    double slidePos = 0.0;      // animated slide index
    int activeSlideIdx = 0;
    std::vector<std::string> slides;

    bool anchoredTop = true;
    bool dimmed = false;
    bool isDragHover = false;
    std::string theme = "matte";  // "matte" | "albumTint"
    bool clock24h = true;
    bool idleClock = true;
    bool showLyricsOnMinimizedDock = false;
    bool showTimerOnMinimizedDock = false;

    int64_t nowMonoUs = 0;
    double animTimeSec = 0.0;
    HitId hoverHitId = HitId::None;
    uint32_t hoverHitData = 0;

    bool dnd = false;
    bool focusQuiet = false;
    int64_t dndRemSec = 0;
    bool updateAvailable = false;
    std::string updateTag;
    std::string statusToast;

    // Music
    MediaState media;
    std::vector<MediaSource> mediaSources;
    cairo_surface_t* albumArt = nullptr;
    double artR = 0.35;
    double artG = 0.45;
    double artB = 0.70;
    bool artColorValid = false;
    std::vector<LyricLine> lyrics;
    bool lyricsSynced = false;
    bool showLyricsPanel = false;
    bool lyricsLoading = false;
    std::string lyricsError;

    // Timer / Focus
    TimerSnapshot timer{};
    TimerMode timerMode = TimerMode::Timer;
    bool timerEditing = false;

    // Shelf & Clipboard
    std::vector<ShelfItem> shelfItems;
    std::unordered_set<uint32_t> selectedIds;
    std::vector<ClipEntry> clips;
    bool clipPaused = false;
    int clipboardSubTab = 0;  // 0 = Files, 1 = Clipboard
    int shelfScroll = 0;
    int clipScroll = 0;

    // Control Center
    int cpuPct = 0;
    int ramPct = 0;
    BatteryInfo battery{};
    int brightnessPct = 80;
    AudioState audio{};
    RadioState radios{};

    // Launcher
    bool launcherOpen = false;
    std::string launcherQuery;
    std::vector<LItem> launcherResults;
    int launcherSel = 0;
    std::string launcherAnswer;
    bool launcherCalcActive = false;

    // Notifications
    bool notifOpen = false;
    std::vector<NotifItem> notifs;
    const NotifItem* activeBanner = nullptr;
    int notifPreview = 0;  // 0 sender+body, 1 sender only, 2 hidden
    int unreadCount = 0;
    int notifScroll = 0;
};

struct NotchBounds {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
};

class NotchRenderer {
public:
    NotchRenderer() = default;

    // Draws the full frame and rebuilds the hit-test table.
    // Returns the active notch rectangle in canvas coordinates (for input region masking).
    NotchBounds Draw(cairo_t* cr, const NotchViewState& st);

    const HitRect* HitTest(double x, double y) const;
    const std::vector<HitRect>& Hits() const { return hits_; }
    const HitRect* FindHit(HitId id, uint32_t data = 0) const;

private:
    void AddHit(double x, double y, double w, double h, HitId id, uint32_t data = 0);

    void DrawNotchShape(cairo_t* cr, const NotchBounds& b, double radius, bool anchoredTop);
    void DrawCollapsedPill(cairo_t* cr, const NotchBounds& b, const NotchViewState& st);
    void DrawTopBar(cairo_t* cr, const NotchBounds& b, const NotchViewState& st);
    void DrawMusicSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st);
    void DrawClockSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st);
    void DrawClipboardSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st);
    void DrawControlsSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st);
    void DrawLauncherOverlay(cairo_t* cr, const NotchBounds& b, const NotchViewState& st);
    void DrawNotifDrawer(cairo_t* cr, const NotchBounds& b, const NotchViewState& st);

    std::vector<HitRect> hits_;
};

}  // namespace mydock::linux_app
