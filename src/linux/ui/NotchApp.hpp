#pragma once
// GTK4 native notch application: transparent top-edge window (optional
// gtk4-layer-shell anchoring with GNOME Wayland/X11 floating fallback),
// spring animations, input controllers, drag-and-drop shelf, clipboard
// history monitor, MPRIS2 media, D-Bus notifications, IPC server, launcher.

#include "core/Config.hpp"
#include "core/FileShelf.hpp"
#include "core/LauncherCore.hpp"
#include "core/LyricsParser.hpp"
#include "core/Spring.hpp"
#include "core/SysInfo.hpp"
#include "core/TimerEngine.hpp"
#include "platform/HttpClient.hpp"
#include "platform/IpcServer.hpp"
#include "platform/MediaMpris.hpp"
#include "platform/NotifDbus.hpp"
#include "ui/NotchRenderer.hpp"

#include <gtk/gtk.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mydock::linux_app {

enum class InitialAction {
    None,
    Show,
    Toggle,
    Launcher,
    Clipboard,
    CheckUpdate
};

class NotchApp {
public:
    explicit NotchApp(InitialAction initial = InitialAction::None);
    ~NotchApp();

    NotchApp(const NotchApp&) = delete;
    NotchApp& operator=(const NotchApp&) = delete;

    // Runs the GTK4 application main loop. Returns process exit code.
    int Run(int argc, char** argv);

private:
    // GTK lifecycle
    static void OnActivate(GtkApplication* app, gpointer userData);
    static void OnShutdown(GtkApplication* app, gpointer userData);
    static void OnDraw(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer userData);
    static gboolean OnTick(GtkWidget* widget, GdkFrameClock* clock, gpointer userData);
    static gboolean OnPeriodic(gpointer userData);
    static gboolean OnIpcReadable(gint fd, GIOCondition cond, gpointer userData);
    static gboolean OnHoverExpandTimeout(gpointer userData);
    static gboolean OnLeaveCollapseTimeout(gpointer userData);
    static gboolean OnIdleDispatch(gpointer userData);

    // Input controllers
    static void OnMotionEnter(GtkEventControllerMotion* ctrl, double x, double y, gpointer userData);
    static void OnMotion(GtkEventControllerMotion* ctrl, double x, double y, gpointer userData);
    static void OnMotionLeave(GtkEventControllerMotion* ctrl, gpointer userData);
    static void OnClickPressed(GtkGestureClick* gesture, int nPress, double x, double y, gpointer userData);
    static void OnClickReleased(GtkGestureClick* gesture, int nPress, double x, double y, gpointer userData);
    static void OnRightClick(GtkGestureClick* gesture, int nPress, double x, double y, gpointer userData);
    static gboolean OnScroll(GtkEventControllerScroll* ctrl, double dx, double dy, gpointer userData);
    static gboolean OnKeyPressed(GtkEventControllerKey* ctrl,
                                 guint keyval,
                                 guint keycode,
                                 GdkModifierType state,
                                 gpointer userData);

    // Drag and drop & clipboard
    static GdkDragAction OnDropEnter(GtkDropTarget* target, double x, double y, gpointer userData);
    static void OnDropLeave(GtkDropTarget* target, gpointer userData);
    static gboolean OnDrop(GtkDropTarget* target, const GValue* value, double x, double y, gpointer userData);
    static GdkContentProvider* OnDragPrepare(GtkDragSource* source, double x, double y, gpointer userData);
    static void OnDragEnd(GtkDragSource* source, GdkDrag* drag, gboolean deleteData, gpointer userData);
    static void OnClipboardChanged(GdkClipboard* clipboard, gpointer userData);
    static void OnClipboardTextRead(GObject* source, GAsyncResult* res, gpointer userData);

    // Context menu actions
    static void OnActionLauncher(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionClipboard(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionSettings(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionDnd(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionDnd30(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionDnd60(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionUpdate(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionHide(GSimpleAction* action, GVariant* param, gpointer userData);
    static void OnActionQuit(GSimpleAction* action, GVariant* param, gpointer userData);

    void BuildWindow();
    void BuildContextMenu();
    void ApplyLayerShellAndMonitor();
    void UpdateInputRegion(const NotchBounds& b);
    void UpdateKeyboardMode();
    void UpdateSpringTargets();
    void LoadAlbumArt(const std::string& path, bool isTemp = false);
    void UpdateAlbumArt(const MediaState& st);
    void ClearAlbumArt();
    void FetchLyricsIfNeeded(bool force = false);
    void StartSysWorker();
    void StopSysWorker();
    void SysWorkerLoop();
    void EnqueueSysAction(std::function<void(SysInfo&)> fn);
    void RefreshSysInfo();
    void RefreshFileIndex();
    void ReloadConfig();
    void ShowToast(const std::string& msg, int durationMs = 1800);
    void OpenLauncher();
    void CloseLauncher();
    void RefreshLauncherResults();
    void ExecuteLauncherItem(const LItem& item);
    void SwitchToSlide(const std::string& id);
    void HandleHitClick(const HitRect& hit, double x, double y);
    void HandleSliderDrag(HitId id, double x);
    std::string HandleIpcCommand(const std::string& cmd);
    void OpenSettingsApp();
    void TriggerUpdateCheck(bool manual);
    void OpenUrl(const std::string& url);
    void CopyToClipboard(const std::string& text);
    void PostToMain(std::function<void()> fn);
    void SetExpanded(bool expand);
    void SetVisible(bool visible);
    void HandleCommand(int lcmd, double num = 0.0);
    bool IsMediaStale(int64_t nowUs) const;

    struct SysInfoSnapshot {
        int cpuPct = 0;
        int ramPct = 0;
        BatteryInfo battery{};
        int brightnessPct = -1;
        AudioState audio{};
        RadioState radios{};
    };

    InitialAction initialAction_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);

    // Core state & services
    Config config_;
    FileShelf shelf_;
    TimerEngine timer_;
    LauncherCore launcher_;
    SysInfo sysInfo_;
    IpcServer ipc_;
    MediaMpris media_;
    NotifDbus notif_;
    HttpClient http_;
    NotchRenderer renderer_;

    // GTK widgets
    GtkApplication* app_ = nullptr;
    GtkWidget* window_ = nullptr;
    GtkWidget* drawingArea_ = nullptr;
    GtkWidget* popover_ = nullptr;
    GdkClipboard* clipboard_ = nullptr;
    GCancellable* clipCancellable_ = nullptr;
    guint ipcSourceId_ = 0;
    guint periodicTimerId_ = 0;
    guint hoverTimerId_ = 0;
    guint leaveTimerId_ = 0;
    gulong clipHandlerId_ = 0;
    guint tickId_ = 0;

    // Layout & animation springs
    bool anchoredTop_ = false;
    bool visible_ = true;
    bool expanded_ = false;
    bool pointerInside_ = false;
    bool isDragHover_ = false;
    HitId draggingSlider_ = HitId::None;
    HitId hoverHitId_ = HitId::None;
    uint32_t hoverHitData_ = 0;

    Spring wSpring_;
    Spring hSpring_;
    Spring expandSpring_;
    Spring slideSpring_;

    int64_t lastTickUs_ = 0;
    int64_t startMonoUs_ = 0;
    int64_t toastUntilUs_ = 0;
    std::string statusToast_;

    NotchBounds lastInputBounds_{};
    bool hasInputBounds_ = false;

    // Slides & sub-tabs
    std::vector<std::string> activeSlides_;
    int activeSlideIdx_ = 0;
    int clipboardSubTab_ = 0;
    int shelfScroll_ = 0;
    int clipScroll_ = 0;
    int notifScroll_ = 0;
    std::vector<uint32_t> draggedShelfIds_;

    // Media & lyrics & art
    std::string loadedArtPath_;
    std::string requestedArtUrl_;
    std::string downloadedArtPath_;
    cairo_surface_t* albumArt_ = nullptr;
    double artR_ = 0.35;
    double artG_ = 0.45;
    double artB_ = 0.70;
    bool artColorValid_ = false;

    std::string lastLyricsKey_;
    std::vector<LyricLine> lyrics_;
    bool lyricsSynced_ = false;
    bool showLyricsPanel_ = false;
    bool lyricsLoading_ = false;
    std::string lyricsError_;

    // Telemetry cache
    int cpuPct_ = 0;
    int ramPct_ = 0;
    BatteryInfo battery_{};
    int brightnessPct_ = -1;
    AudioState audio_{};
    RadioState radios_{};
    int periodicTickCount_ = 0;
    std::mutex sysMtx_;
    std::condition_variable sysCv_;
    bool sysStop_ = false;
    bool sysRefreshPending_ = false;
    int pendingVolPct_ = -1;
    int pendingBrightPct_ = -1;
    std::deque<std::function<void(SysInfo&)>> sysActions_;
    std::thread sysWorker_;

    // Background file search indexing
    std::vector<std::string> indexedSearchFolders_;
    std::atomic<bool> stopFileScan_{false};
    std::atomic<bool> fileScanBusy_{false};
    std::atomic<bool> fileScanPending_{false};
    std::thread fileScanThread_;

    // Launcher state
    bool launcherOpen_ = false;
    std::string launcherQuery_;
    std::vector<LItem> launcherResults_;
    int launcherSel_ = 0;
    std::string launcherAnswer_;
    bool launcherCalcActive_ = false;

    // Notifications & updates
    bool notifOpen_ = false;
    bool updateAvailable_ = false;
    std::string updateTag_;
    std::string updateUrl_;

    // Clipboard dedup
    std::string lastClipText_;
};

}  // namespace mydock::linux_app
