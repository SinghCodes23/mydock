#include "ui/NotchApp.hpp"

#include "core/Version.hpp"

#include <glib-unix.h>

#ifdef MYDOCK_HAS_LAYER_SHELL
#include <gtk4-layer-shell.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <unistd.h>

namespace mydock::linux_app {

namespace {

constexpr double kCanvasW = 740.0;
constexpr double kCanvasH = 340.0;
constexpr double kCollapsedBaseW = 200.0;
constexpr double kCollapsedH = 34.0;
constexpr double kExpandedW = 620.0;
constexpr double kExpandedH = 212.0;
constexpr double kExpandedLyricsH = 290.0;
constexpr double kLauncherH = 310.0;
constexpr double kNotifH = 292.0;

struct IdleTask {
    std::shared_ptr<std::atomic<bool>> alive;
    std::function<void()> fn;
};

struct ClipReadCtx {
    NotchApp* self = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
};

int MaxShelfScroll(size_t count) {
    const int cols = 3;
    const int totalRows = (static_cast<int>(count) + cols - 1) / cols;
    return std::max(0, totalRows - 2);
}

int MaxClipScroll(size_t count) {
    return std::max(0, static_cast<int>(count) - 3);
}

int MaxNotifScroll(size_t count) {
    return std::max(0, static_cast<int>(count) - 4);
}

std::string SelfDir() {
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        std::filesystem::path p(buf);
        return p.parent_path().string();
    }
    return {};
}

int CurrentEpochDay() {
    return static_cast<int>(std::time(nullptr) / 86400);
}

std::string ShellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

std::string DetectTerminalPrefix() {
    const char* candidates[] = {
        "xdg-terminal-exec",
        "x-terminal-emulator",
        "gnome-terminal",
        "konsole",
        "kitty",
        "alacritty",
        "xfce4-terminal",
        "xterm",
    };
    for (const char* bin : candidates) {
        gchar* found = g_find_program_in_path(bin);
        if (found) {
            g_free(found);
            if (std::strcmp(bin, "gnome-terminal") == 0) return "gnome-terminal -- ";
            if (std::strcmp(bin, "xdg-terminal-exec") == 0) return "xdg-terminal-exec ";
            return std::string(bin) + " -e ";
        }
    }
    return {};
}

void ApplyCss() {
    static const char* kCss =
        "window.mydock-window {"
        "  background: transparent;"
        "  background-color: transparent;"
        "  box-shadow: none;"
        "}"
        "popover.mydock-menu > contents {"
        "  background-color: #161618;"
        "  color: #f4f4f6;"
        "  border: 1px solid rgba(255,255,255,0.12);"
        "  border-radius: 12px;"
        "  padding: 6px;"
        "}"
        "popover.mydock-menu modelbutton {"
        "  border-radius: 8px;"
        "  padding: 6px 12px;"
        "}"
        "popover.mydock-menu modelbutton:hover {"
        "  background-color: rgba(255,255,255,0.12);"
        "}";

    GtkCssProvider* provider = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, kCss);
#else
    gtk_css_provider_load_from_data(provider, kCss, -1);
#endif
    if (GdkDisplay* display = gdk_display_get_default()) {
        gtk_style_context_add_provider_for_display(
            display, GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_unref(provider);
}

}  // namespace

NotchApp::NotchApp(InitialAction initial)
    : initialAction_(initial) {
    wSpring_.k = kExpandK;
    wSpring_.c = kExpandC;
    wSpring_.Snap(static_cast<float>(kCollapsedBaseW));
    hSpring_.k = kExpandK;
    hSpring_.c = kExpandC;
    hSpring_.Snap(static_cast<float>(kCollapsedH));
    expandSpring_.k = kExpandK;
    expandSpring_.c = kExpandC;
    expandSpring_.Snap(0.0f);
    slideSpring_.k = kSlideK;
    slideSpring_.c = kSlideC;
    slideSpring_.Snap(0.0f);
}

NotchApp::~NotchApp() {
    alive_->store(false);
    if (ipcSourceId_) {
        g_source_remove(ipcSourceId_);
        ipcSourceId_ = 0;
    }
    if (periodicTimerId_) {
        g_source_remove(periodicTimerId_);
        periodicTimerId_ = 0;
    }
    if (hoverTimerId_) {
        g_source_remove(hoverTimerId_);
        hoverTimerId_ = 0;
    }
    if (leaveTimerId_) {
        g_source_remove(leaveTimerId_);
        leaveTimerId_ = 0;
    }
    if (clipboard_ && clipHandlerId_) {
        g_signal_handler_disconnect(clipboard_, clipHandlerId_);
        clipHandlerId_ = 0;
    }
    if (clipCancellable_) {
        g_cancellable_cancel(clipCancellable_);
        g_clear_object(&clipCancellable_);
    }
    if (drawingArea_ && tickId_) {
        gtk_widget_remove_tick_callback(drawingArea_, tickId_);
        tickId_ = 0;
    }
    if (popover_) {
        gtk_widget_unparent(popover_);
        popover_ = nullptr;
    }
    StopSysWorker();
    stopFileScan_.store(true);
    if (fileScanThread_.joinable()) {
        fileScanThread_.join();
    }
    http_.Shutdown();
    media_.Stop();
    notif_.Stop();
    ipc_.Stop();
    ClearAlbumArt();
    if (app_) {
        g_object_unref(app_);
        app_ = nullptr;
    }
}

int NotchApp::Run(int argc, char** argv) {
    if (!ipc_.Start()) {
        return 0;
    }

    FileShelf::PurgeStaleTemp();
    config_.Load();
    activeSlides_ = config_.EnabledSlides();
    if (activeSlides_.empty()) {
        activeSlides_ = {"clipboard", "music", "clock", "controls"};
    }
    // Prefer starting on music if enabled, else index 0
    for (size_t i = 0; i < activeSlides_.size(); ++i) {
        if (activeSlides_[i] == "music") {
            activeSlideIdx_ = static_cast<int>(i);
            slideSpring_.Snap(static_cast<float>(activeSlideIdx_));
            break;
        }
    }

    shelf_.SetDropLimit(config_.autoCleanAfterDrops);
    timer_.ConfigureFocus(config_.focusWorkMin, config_.focusBreakMin, config_.focusLongMin);
    launcher_.SetWebPrefixes(config_.webPrefixes);
    launcher_.ScanDesktopEntries();

    app_ = gtk_application_new("io.github.singhcodes23.mydock", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app_, "activate", G_CALLBACK(&NotchApp::OnActivate), this);
    g_signal_connect(app_, "shutdown", G_CALLBACK(&NotchApp::OnShutdown), this);

    // Do not forward custom CLI flags like --launcher into GApplication's option parser.
    (void)argc;
    char* fakeArgv[] = {argv[0], nullptr};
    return g_application_run(G_APPLICATION(app_), 1, fakeArgv);
}

void NotchApp::OnActivate(GtkApplication* /*app*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (self->window_) {
        gtk_window_present(GTK_WINDOW(self->window_));
        return;
    }

    self->startMonoUs_ = g_get_monotonic_time();
    self->lastTickUs_ = self->startMonoUs_;

    ApplyCss();
    self->BuildWindow();
    self->BuildContextMenu();
    self->StartSysWorker();
    self->RefreshSysInfo();
    self->RefreshFileIndex();

    // IPC fd watch
    if (self->ipc_.Fd() >= 0) {
        self->ipcSourceId_ = g_unix_fd_add(
            self->ipc_.Fd(),
            static_cast<GIOCondition>(G_IO_IN | G_IO_ERR | G_IO_HUP),
            &NotchApp::OnIpcReadable,
            self);
    }

    // Periodic refresh (1s)
    self->periodicTimerId_ = g_timeout_add(1000, &NotchApp::OnPeriodic, self);

    // Clipboard monitor
    if (GdkDisplay* disp = gdk_display_get_default()) {
        self->clipboard_ = gdk_display_get_clipboard(disp);
        if (self->clipboard_) {
            if (!self->clipCancellable_) {
                self->clipCancellable_ = g_cancellable_new();
            }
            self->clipHandlerId_ = g_signal_connect(
                self->clipboard_, "changed", G_CALLBACK(&NotchApp::OnClipboardChanged), self);
        }
    }

    // Start MPRIS2 media monitor
    self->media_.Start([self](const MediaState& st) {
        self->UpdateAlbumArt(st);
        self->FetchLyricsIfNeeded(false);
        self->UpdateSpringTargets();
        if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
    });

    // Start notification monitor
    self->notif_.SetRules(self->config_.notifRules);
    self->notif_.Start(
        self->config_.notifListen,
        [self](const NotifItem& /*item*/) {
            self->UpdateSpringTargets();
            if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
        },
        [self]() {
            self->UpdateSpringTargets();
            if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
        });

    // Weekly update check
    if (self->config_.updateCheck) {
        const int today = CurrentEpochDay();
        if (today - self->config_.lastUpdateDay >= 7) {
            self->TriggerUpdateCheck(false);
        } else if (!self->config_.updateSeen.empty() && IsNewerVersion(self->config_.updateSeen)) {
            self->updateAvailable_ = true;
            self->updateTag_ = self->config_.updateSeen;
            self->updateUrl_ = kReleasesUrl;
        }
    }

    // Initial CLI action
    switch (self->initialAction_) {
        case InitialAction::Toggle:
        case InitialAction::Show:
            self->SetExpanded(true);
            break;
        case InitialAction::Launcher:
            self->OpenLauncher();
            break;
        case InitialAction::Clipboard:
            self->SwitchToSlide("clipboard");
            self->clipboardSubTab_ = 1;
            self->SetExpanded(true);
            break;
        case InitialAction::CheckUpdate:
            self->TriggerUpdateCheck(true);
            break;
        case InitialAction::None:
            break;
    }

    self->UpdateSpringTargets();
    gtk_window_present(GTK_WINDOW(self->window_));
}

void NotchApp::OnShutdown(GtkApplication* /*app*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->alive_->store(false);
    if (self->ipcSourceId_) {
        g_source_remove(self->ipcSourceId_);
        self->ipcSourceId_ = 0;
    }
    if (self->periodicTimerId_) {
        g_source_remove(self->periodicTimerId_);
        self->periodicTimerId_ = 0;
    }
    if (self->hoverTimerId_) {
        g_source_remove(self->hoverTimerId_);
        self->hoverTimerId_ = 0;
    }
    if (self->leaveTimerId_) {
        g_source_remove(self->leaveTimerId_);
        self->leaveTimerId_ = 0;
    }
    if (self->drawingArea_ && self->tickId_) {
        gtk_widget_remove_tick_callback(self->drawingArea_, self->tickId_);
        self->tickId_ = 0;
    }
    if (self->clipboard_ && self->clipHandlerId_) {
        g_signal_handler_disconnect(self->clipboard_, self->clipHandlerId_);
        self->clipHandlerId_ = 0;
    }
    if (self->clipCancellable_) {
        g_cancellable_cancel(self->clipCancellable_);
        g_clear_object(&self->clipCancellable_);
    }
    self->StopSysWorker();
    self->stopFileScan_.store(true);
    if (self->fileScanThread_.joinable()) {
        self->fileScanThread_.join();
    }
    self->http_.Shutdown();
    self->media_.Stop();
    self->notif_.Stop();
    self->ipc_.Stop();
}

void NotchApp::BuildWindow() {
    window_ = gtk_application_window_new(app_);
    gtk_window_set_title(GTK_WINDOW(window_), "mydock");
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window_), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(window_), static_cast<int>(kCanvasW), static_cast<int>(kCanvasH));
    gtk_widget_add_css_class(window_, "mydock-window");

    ApplyLayerShellAndMonitor();

    drawingArea_ = gtk_drawing_area_new();
    gtk_widget_set_size_request(drawingArea_, static_cast<int>(kCanvasW), static_cast<int>(kCanvasH));
    gtk_widget_set_focusable(drawingArea_, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(drawingArea_), &NotchApp::OnDraw, this, nullptr);
    gtk_window_set_child(GTK_WINDOW(window_), drawingArea_);

    tickId_ = gtk_widget_add_tick_callback(drawingArea_, &NotchApp::OnTick, this, nullptr);

    // Motion controller
    GtkEventController* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(&NotchApp::OnMotionEnter), this);
    g_signal_connect(motion, "motion", G_CALLBACK(&NotchApp::OnMotion), this);
    g_signal_connect(motion, "leave", G_CALLBACK(&NotchApp::OnMotionLeave), this);
    gtk_widget_add_controller(drawingArea_, motion);

    // Primary click gesture
    GtkGesture* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(&NotchApp::OnClickPressed), this);
    g_signal_connect(click, "released", G_CALLBACK(&NotchApp::OnClickReleased), this);
    gtk_widget_add_controller(drawingArea_, GTK_EVENT_CONTROLLER(click));

    // Right click gesture
    GtkGesture* rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rclick, "pressed", G_CALLBACK(&NotchApp::OnRightClick), this);
    gtk_widget_add_controller(drawingArea_, GTK_EVENT_CONTROLLER(rclick));

    // Scroll controller
    GtkEventController* scroll = gtk_event_controller_scroll_new(
        static_cast<GtkEventControllerScrollFlags>(
            GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES | GTK_EVENT_CONTROLLER_SCROLL_DISCRETE));
    g_signal_connect(scroll, "scroll", G_CALLBACK(&NotchApp::OnScroll), this);
    gtk_widget_add_controller(drawingArea_, scroll);

    // Keyboard controller
    GtkEventController* key = gtk_event_controller_key_new();
    g_signal_connect(key, "key-pressed", G_CALLBACK(&NotchApp::OnKeyPressed), this);
    gtk_widget_add_controller(drawingArea_, key);

    // Drag-in target (files from file manager)
    GtkDropTarget* drop = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
    g_signal_connect(drop, "enter", G_CALLBACK(&NotchApp::OnDropEnter), this);
    g_signal_connect(drop, "leave", G_CALLBACK(&NotchApp::OnDropLeave), this);
    g_signal_connect(drop, "drop", G_CALLBACK(&NotchApp::OnDrop), this);
    gtk_widget_add_controller(drawingArea_, GTK_EVENT_CONTROLLER(drop));

    // Drag-out source (staged shelf items)
    GtkDragSource* drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, GDK_ACTION_COPY);
    g_signal_connect(drag, "prepare", G_CALLBACK(&NotchApp::OnDragPrepare), this);
    g_signal_connect(drag, "drag-end", G_CALLBACK(&NotchApp::OnDragEnd), this);
    gtk_widget_add_controller(drawingArea_, GTK_EVENT_CONTROLLER(drag));
}

void NotchApp::ApplyLayerShellAndMonitor() {
#ifdef MYDOCK_HAS_LAYER_SHELL
    if (gtk_layer_is_supported()) {
        anchoredTop_ = true;
        if (!gtk_layer_is_layer_window(GTK_WINDOW(window_))) {
            gtk_layer_init_for_window(GTK_WINDOW(window_));
            gtk_layer_set_namespace(GTK_WINDOW(window_), "mydock");
            gtk_layer_set_layer(GTK_WINDOW(window_), GTK_LAYER_SHELL_LAYER_OVERLAY);
            gtk_layer_set_anchor(GTK_WINDOW(window_), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
            gtk_layer_set_exclusive_zone(GTK_WINDOW(window_), 0);
            gtk_layer_set_keyboard_mode(GTK_WINDOW(window_), GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
        }

        if (config_.offsetX >= 0) {
            gtk_layer_set_margin(GTK_WINDOW(window_), GTK_LAYER_SHELL_EDGE_LEFT, config_.offsetX * 2);
            gtk_layer_set_margin(GTK_WINDOW(window_), GTK_LAYER_SHELL_EDGE_RIGHT, 0);
        } else {
            gtk_layer_set_margin(GTK_WINDOW(window_), GTK_LAYER_SHELL_EDGE_LEFT, 0);
            gtk_layer_set_margin(GTK_WINDOW(window_), GTK_LAYER_SHELL_EDGE_RIGHT, -config_.offsetX * 2);
        }

        if (GdkDisplay* disp = gdk_display_get_default()) {
            GListModel* monitors = gdk_display_get_monitors(disp);
            const guint count = monitors ? g_list_model_get_n_items(monitors) : 0;
            if (count > 0) {
                const guint idx = static_cast<guint>(std::clamp(config_.monitorIndex, 0, static_cast<int>(count) - 1));
                auto* mon = static_cast<GdkMonitor*>(g_list_model_get_item(monitors, idx));
                if (mon) {
                    gtk_layer_set_monitor(GTK_WINDOW(window_), mon);
                    g_object_unref(mon);
                }
            }
        }
        return;
    }
#endif
    anchoredTop_ = false;
}

void NotchApp::UpdateKeyboardMode() {
#ifdef MYDOCK_HAS_LAYER_SHELL
    if (anchoredTop_ && window_) {
        gtk_layer_set_keyboard_mode(
            GTK_WINDOW(window_),
            (launcherOpen_ || expanded_) ? GTK_LAYER_SHELL_KEYBOARD_MODE_ON_DEMAND
                                         : GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
    }
#endif
}

void NotchApp::BuildContextMenu() {
    GSimpleActionGroup* group = g_simple_action_group_new();
    const GActionEntry entries[] = {
        {"launcher", &NotchApp::OnActionLauncher, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"clipboard", &NotchApp::OnActionClipboard, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"settings", &NotchApp::OnActionSettings, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"dnd", &NotchApp::OnActionDnd, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"dnd30", &NotchApp::OnActionDnd30, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"dnd60", &NotchApp::OnActionDnd60, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"update", &NotchApp::OnActionUpdate, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"hide", &NotchApp::OnActionHide, nullptr, nullptr, nullptr, {0, 0, 0}},
        {"quit", &NotchApp::OnActionQuit, nullptr, nullptr, nullptr, {0, 0, 0}},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(group), entries, G_N_ELEMENTS(entries), this);
    gtk_widget_insert_action_group(window_, "notch", G_ACTION_GROUP(group));
    g_object_unref(group);

    GMenu* dndMenu = g_menu_new();
    g_menu_append(dndMenu, "Toggle On / Off", "notch.dnd");
    g_menu_append(dndMenu, "Pause for 30 Minutes", "notch.dnd30");
    g_menu_append(dndMenu, "Pause for 1 Hour", "notch.dnd60");

    GMenu* menu = g_menu_new();
    g_menu_append(menu, "Open Launcher", "notch.launcher");
    g_menu_append(menu, "Files & Clipboard", "notch.clipboard");
    g_menu_append_submenu(menu, "Do Not Disturb", G_MENU_MODEL(dndMenu));
    g_object_unref(dndMenu);
    g_menu_append(menu, "Settings…", "notch.settings");
    g_menu_append(menu, "Check for Updates", "notch.update");
    g_menu_append(menu, "Hide Notch", "notch.hide");
    g_menu_append(menu, "Quit mydock", "notch.quit");

    popover_ = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    gtk_popover_set_has_arrow(GTK_POPOVER(popover_), FALSE);
    gtk_widget_add_css_class(popover_, "mydock-menu");
    gtk_widget_set_parent(popover_, drawingArea_);
}

void NotchApp::UpdateInputRegion(const NotchBounds& b) {
    if (!window_) return;
    if (hasInputBounds_ &&
        std::abs(b.x - lastInputBounds_.x) < 1.0 &&
        std::abs(b.y - lastInputBounds_.y) < 1.0 &&
        std::abs(b.w - lastInputBounds_.w) < 1.0 &&
        std::abs(b.h - lastInputBounds_.h) < 1.0) {
        return;
    }
    lastInputBounds_ = b;
    hasInputBounds_ = true;

    GdkSurface* surface = gtk_native_get_surface(GTK_NATIVE(window_));
    if (!surface) return;

    const int pad = anchoredTop_ ? 12 : 4;
    cairo_rectangle_int_t rect;
    rect.x = std::max(0, static_cast<int>(std::floor(b.x)) - pad);
    rect.y = std::max(0, static_cast<int>(std::floor(b.y)));
    rect.width = std::max(1, static_cast<int>(std::ceil(b.w)) + pad * 2);
    rect.height = std::max(1, static_cast<int>(std::ceil(b.h)) + 6);

    cairo_region_t* region = cairo_region_create_rectangle(&rect);
    gdk_surface_set_input_region(surface, region);
    cairo_region_destroy(region);
}

void NotchApp::UpdateSpringTargets() {
    const int64_t nowUs = g_get_monotonic_time();
    if (expanded_ || launcherOpen_ || notifOpen_) {
        wSpring_.k = kExpandK;
        wSpring_.c = kExpandC;
        hSpring_.k = kExpandK;
        hSpring_.c = kExpandC;
        expandSpring_.k = kExpandK;
        expandSpring_.c = kExpandC;

        wSpring_.target = static_cast<float>(kExpandedW);
        if (launcherOpen_) {
            hSpring_.target = static_cast<float>(kLauncherH);
        } else if (notifOpen_) {
            hSpring_.target = static_cast<float>(kNotifH);
        } else if (showLyricsPanel_ && activeSlideIdx_ < static_cast<int>(activeSlides_.size()) &&
                   activeSlides_[activeSlideIdx_] == "music") {
            hSpring_.target = static_cast<float>(kExpandedLyricsH);
        } else {
            hSpring_.target = static_cast<float>(kExpandedH);
        }
        expandSpring_.target = 1.0f;
        return;
    }

    wSpring_.k = kCollapseK;
    wSpring_.c = kCollapseC;
    hSpring_.k = kCollapseK;
    hSpring_.c = kCollapseC;
    expandSpring_.k = kCollapseK;
    expandSpring_.c = kCollapseC;

    double targetW = kCollapsedBaseW;
    const NotifItem* banner = notif_.ActiveBanner(nowUs);
    const TimerSnapshot ts = timer_.Snapshot();
    const bool mediaActive = media_.State().active && !IsMediaStale(nowUs);
    if (ts.alertActive) {
        targetW = 280.0;
    } else if (nowUs < toastUntilUs_ && !statusToast_.empty()) {
        targetW = 300.0;
    } else if (banner && !notif_.IsDnd() && !timer_.IsFocusQuiet()) {
        targetW = 410.0;
    } else if (mediaActive && media_.State().playing && config_.showLyricsOnMinimizedDock && !lyrics_.empty()) {
        targetW = 360.0;
    } else if (mediaActive && media_.State().playing) {
        targetW = 290.0;
    } else if (config_.showTimerOnMinimizedDock && timer_.HasActiveIndicator()) {
        targetW = 240.0;
    }

    wSpring_.target = static_cast<float>(targetW);
    hSpring_.target = static_cast<float>(kCollapsedH);
    expandSpring_.target = 0.0f;
}

void NotchApp::OnDraw(GtkDrawingArea* /*area*/, cairo_t* cr, int width, int height, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    const int64_t nowUs = g_get_monotonic_time();

    NotchViewState st;
    st.canvasW = width;
    st.canvasH = height;
    st.notchW = self->wSpring_.pos;
    st.notchH = self->hSpring_.pos;
    st.expand = std::clamp(self->expandSpring_.pos, 0.0f, 1.0f);
    st.slidePos = self->slideSpring_.pos;
    st.activeSlideIdx = self->activeSlideIdx_;
    st.slides = self->activeSlides_;
    st.anchoredTop = self->anchoredTop_;
    st.dimmed = false;
    st.isDragHover = self->isDragHover_;
    st.theme = self->config_.theme;
    st.clock24h = self->config_.clock24h;
    st.idleClock = self->config_.idleClock;
    st.showLyricsOnMinimizedDock = self->config_.showLyricsOnMinimizedDock;
    st.showTimerOnMinimizedDock = self->config_.showTimerOnMinimizedDock;
    st.nowMonoUs = nowUs;
    st.animTimeSec = static_cast<double>(nowUs - self->startMonoUs_) / 1000000.0;
    st.hoverHitId = self->hoverHitId_;
    st.hoverHitData = self->hoverHitData_;
    st.dnd = self->notif_.IsDnd();
    st.focusQuiet = self->timer_.IsFocusQuiet();
    st.dndRemSec = self->notif_.DndRemainingSec();
    st.updateAvailable = self->updateAvailable_;
    st.updateTag = self->updateTag_;
    if (nowUs < self->toastUntilUs_) {
        st.statusToast = self->statusToast_;
    }

    st.media = self->media_.State();
    st.mediaSources = self->media_.Sources();
    if (self->IsMediaStale(nowUs)) {
        st.media.active = false;
    }
    st.albumArt = self->albumArt_;
    st.artR = self->artR_;
    st.artG = self->artG_;
    st.artB = self->artB_;
    st.artColorValid = self->artColorValid_;
    st.lyrics = self->lyrics_;
    st.lyricsSynced = self->lyricsSynced_;
    st.showLyricsPanel = self->showLyricsPanel_;
    st.lyricsLoading = self->lyricsLoading_;
    st.lyricsError = self->lyricsError_;

    st.timer = self->timer_.Snapshot();
    st.timerMode = st.timer.mode;
    st.timerEditing = self->timer_.IsEditing();

    st.shelfItems = self->shelf_.Items();
    st.selectedIds = self->shelf_.Selected();
    st.clips = self->shelf_.Clips();
    st.clipPaused = self->shelf_.ClipPaused();
    st.clipboardSubTab = self->clipboardSubTab_;
    st.shelfScroll = self->shelfScroll_;
    st.clipScroll = self->clipScroll_;

    st.cpuPct = self->cpuPct_;
    st.ramPct = self->ramPct_;
    st.battery = self->battery_;
    st.brightnessPct = self->brightnessPct_;
    st.audio = self->audio_;
    st.radios = self->radios_;

    st.launcherOpen = self->launcherOpen_;
    st.launcherQuery = self->launcherQuery_;
    st.launcherResults = self->launcherResults_;
    st.launcherSel = self->launcherSel_;
    st.launcherAnswer = self->launcherAnswer_;
    st.launcherCalcActive = self->launcherCalcActive_;

    st.notifOpen = self->notifOpen_;
    st.notifs = self->notif_.Items();
    st.activeBanner = self->notif_.ActiveBanner(nowUs);
    st.notifPreview = self->config_.notifPreview;
    st.unreadCount = self->notif_.UnreadCount();
    st.notifScroll = self->notifScroll_;

    const NotchBounds bounds = self->renderer_.Draw(cr, st);
    self->UpdateInputRegion(bounds);
}

gboolean NotchApp::OnTick(GtkWidget* widget, GdkFrameClock* /*clock*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    const int64_t nowUs = g_get_monotonic_time();
    const float dt = std::clamp(static_cast<float>(nowUs - self->lastTickUs_) / 1000000.0f, 0.001f, 0.05f);
    const int64_t deltaMs = std::clamp<int64_t>((nowUs - self->lastTickUs_) / 1000, 0, 100);
    self->lastTickUs_ = nowUs;

    bool dirty = false;
    dirty |= self->wSpring_.Step(dt);
    dirty |= self->hSpring_.Step(dt);
    dirty |= self->expandSpring_.Step(dt);
    dirty |= self->slideSpring_.Step(dt);

    if (deltaMs > 0) {
        const bool alertFired = self->timer_.Tick(deltaMs);
        if (alertFired) {
            const TimerSnapshot ts = self->timer_.Snapshot();
            if (ts.mode == TimerMode::Focus) {
                if (ts.statusLabel == "Session complete") {
                    self->notif_.PushLocal("mydock", "Focus session complete", "All 4 rounds finished.", 1);
                } else if (ts.focusPhase == FocusPhase::Work) {
                    self->notif_.PushLocal("mydock", "Break finished",
                                           "Back to focus round " + std::to_string(ts.focusRound) + ".", 1);
                } else if (ts.focusPhase == FocusPhase::ShortBreak) {
                    self->notif_.PushLocal("mydock", "Focus round complete", "Time for a short break.", 1);
                } else {
                    self->notif_.PushLocal("mydock", "Focus round complete", "Time for a long break.", 1);
                }
            } else {
                self->notif_.PushLocal("mydock", "Timer finished", "Your countdown has completed.", 2);
            }
            self->SwitchToSlide("clock");
            self->SetExpanded(true);
            dirty = true;
        }
    }

    if (self->media_.State().playing || self->timer_.Snapshot().alertActive || self->launcherOpen_) {
        dirty = true;
    }
    if (self->toastUntilUs_ > 0 && nowUs >= self->toastUntilUs_) {
        self->toastUntilUs_ = 0;
        self->statusToast_.clear();
        self->UpdateSpringTargets();
        dirty = true;
    }
    if (self->timer_.HasActiveIndicator()) {
        dirty = true;
    }

    if (dirty) {
        gtk_widget_queue_draw(widget);
    }
    return G_SOURCE_CONTINUE;
}

gboolean NotchApp::OnPeriodic(gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    ++self->periodicTickCount_;

    if (self->expanded_ && self->activeSlideIdx_ < static_cast<int>(self->activeSlides_.size()) &&
        self->activeSlides_[self->activeSlideIdx_] == "controls") {
        self->RefreshSysInfo();
    } else if (self->periodicTickCount_ % 5 == 0) {
        self->RefreshSysInfo();
    }

    if (self->media_.State().playing) {
        self->media_.PollPosition();
    }

    self->UpdateSpringTargets();
    if (self->drawingArea_) {
        gtk_widget_queue_draw(self->drawingArea_);
    }
    return G_SOURCE_CONTINUE;
}

gboolean NotchApp::OnIpcReadable(gint /*fd*/, GIOCondition /*cond*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->ipc_.Poll([self](const std::string& cmd) { return self->HandleIpcCommand(cmd); });
    return G_SOURCE_CONTINUE;
}

std::string NotchApp::HandleIpcCommand(const std::string& cmd) {
    if (cmd == "ping") return "pong";
    if (cmd == "status") return expanded_ ? "expanded" : (visible_ ? "collapsed" : "hidden");
    if (cmd == "toggle") {
        if (!visible_) SetVisible(true);
        SetExpanded(!expanded_);
        return "ok";
    }
    if (cmd == "show") {
        SetVisible(true);
        SetExpanded(true);
        return "ok";
    }
    if (cmd == "hide") {
        SetExpanded(false);
        SetVisible(false);
        return "ok";
    }
    if (cmd == "launcher") {
        SetVisible(true);
        OpenLauncher();
        return "ok";
    }
    if (cmd == "clipboard") {
        SetVisible(true);
        SwitchToSlide("clipboard");
        clipboardSubTab_ = 1;
        SetExpanded(true);
        return "ok";
    }
    if (cmd == "lyrics") {
        SetVisible(true);
        HandleCommand(kCmdLyrics);
        return "ok";
    }
    if (cmd == "mic-mute") {
        HandleCommand(kCmdMuteMic);
        return "ok";
    }
    if (cmd == "dnd") {
        HandleCommand(kCmdDnd);
        UpdateSpringTargets();
        if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
        return "ok";
    }
    if (cmd == "reload") {
        ReloadConfig();
        return "ok";
    }
    if (cmd == "check-update") {
        TriggerUpdateCheck(true);
        return "ok";
    }
    if (cmd == "quit") {
        if (app_) g_application_quit(G_APPLICATION(app_));
        return "bye";
    }
    return "unknown";
}

gboolean NotchApp::OnHoverExpandTimeout(gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->hoverTimerId_ = 0;
    if (self->pointerInside_ && !self->expanded_) {
        self->SetExpanded(true);
    }
    return G_SOURCE_REMOVE;
}

gboolean NotchApp::OnLeaveCollapseTimeout(gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->leaveTimerId_ = 0;
    if (!self->pointerInside_ && !self->launcherOpen_ && !self->notifOpen_ && !self->isDragHover_ &&
        (!self->popover_ || !gtk_widget_get_visible(self->popover_))) {
        self->SetExpanded(false);
    }
    return G_SOURCE_REMOVE;
}

void NotchApp::OnMotionEnter(GtkEventControllerMotion* /*ctrl*/, double x, double y, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->pointerInside_ = true;
    if (self->leaveTimerId_) {
        g_source_remove(self->leaveTimerId_);
        self->leaveTimerId_ = 0;
    }
    if (self->config_.expandOnHover && !self->expanded_ && !self->hoverTimerId_) {
        const guint delay = static_cast<guint>(std::clamp(self->config_.hoverDelayMs, 100, 1000));
        self->hoverTimerId_ = g_timeout_add(delay, &NotchApp::OnHoverExpandTimeout, self);
    }
    if (const HitRect* h = self->renderer_.HitTest(x, y)) {
        self->hoverHitId_ = h->id;
        self->hoverHitData_ = h->data;
    }
    gtk_widget_queue_draw(self->drawingArea_);
}

void NotchApp::OnMotion(GtkEventControllerMotion* /*ctrl*/, double x, double y, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (self->draggingSlider_ != HitId::None) {
        self->HandleSliderDrag(self->draggingSlider_, x);
        return;
    }
    HitId newId = HitId::None;
    uint32_t newData = 0;
    if (const HitRect* h = self->renderer_.HitTest(x, y)) {
        newId = h->id;
        newData = h->data;
    }
    if (newId != self->hoverHitId_ || newData != self->hoverHitData_) {
        self->hoverHitId_ = newId;
        self->hoverHitData_ = newData;
        gtk_widget_queue_draw(self->drawingArea_);
    }
}

void NotchApp::OnMotionLeave(GtkEventControllerMotion* /*ctrl*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->pointerInside_ = false;
    self->hoverHitId_ = HitId::None;
    self->hoverHitData_ = 0;
    self->draggingSlider_ = HitId::None;
    if (self->hoverTimerId_) {
        g_source_remove(self->hoverTimerId_);
        self->hoverTimerId_ = 0;
    }
    if (self->expanded_ && !self->launcherOpen_ && !self->notifOpen_ && !self->leaveTimerId_) {
        self->leaveTimerId_ = g_timeout_add(360, &NotchApp::OnLeaveCollapseTimeout, self);
    }
    gtk_widget_queue_draw(self->drawingArea_);
}

void NotchApp::OnClickPressed(GtkGestureClick* /*gesture*/, int /*nPress*/, double x, double y, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    gtk_widget_grab_focus(self->drawingArea_);
    const HitRect* h = self->renderer_.HitTest(x, y);
    if (!h) return;
    if (h->id == HitId::SeekBar || h->id == HitId::VolSlider || h->id == HitId::BrightSlider) {
        self->draggingSlider_ = h->id;
        self->HandleSliderDrag(h->id, x);
        return;
    }
    self->HandleHitClick(*h, x, y);
}

void NotchApp::OnClickReleased(GtkGestureClick* /*gesture*/, int /*nPress*/, double /*x*/, double /*y*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->draggingSlider_ = HitId::None;
}

void NotchApp::OnRightClick(GtkGestureClick* /*gesture*/, int /*nPress*/, double x, double y, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (!self->popover_) return;
    GdkRectangle rect{static_cast<int>(x), static_cast<int>(y), 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(self->popover_), &rect);
    gtk_popover_popup(GTK_POPOVER(self->popover_));
}

gboolean NotchApp::OnScroll(GtkEventControllerScroll* /*ctrl*/, double dx, double dy, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (!self->expanded_ || self->launcherOpen_) return FALSE;

    if (self->notifOpen_) {
        const int maxScroll = MaxNotifScroll(self->notif_.Items().size());
        if (dy > 0) self->notifScroll_ = std::min(maxScroll, self->notifScroll_ + 1);
        else if (dy < 0) self->notifScroll_ = std::max(0, self->notifScroll_ - 1);
        gtk_widget_queue_draw(self->drawingArea_);
        return TRUE;
    }

    const std::string curSlide = (self->activeSlideIdx_ < static_cast<int>(self->activeSlides_.size()))
                                     ? self->activeSlides_[self->activeSlideIdx_]
                                     : "";
    if (curSlide == "clipboard" && std::abs(dy) > std::abs(dx)) {
        if (self->clipboardSubTab_ == 1) {
            const int maxScroll = MaxClipScroll(self->shelf_.Clips().size());
            if (dy > 0) self->clipScroll_ = std::min(maxScroll, self->clipScroll_ + 1);
            else if (dy < 0) self->clipScroll_ = std::max(0, self->clipScroll_ - 1);
        } else {
            const int maxScroll = MaxShelfScroll(self->shelf_.Items().size());
            if (dy > 0) self->shelfScroll_ = std::min(maxScroll, self->shelfScroll_ + 1);
            else if (dy < 0) self->shelfScroll_ = std::max(0, self->shelfScroll_ - 1);
        }
        gtk_widget_queue_draw(self->drawingArea_);
        return TRUE;
    }

    const double delta = (std::abs(dx) > std::abs(dy)) ? dx : dy;
    if (std::abs(delta) > 0.1 && !self->activeSlides_.empty()) {
        const int dir = (delta > 0) ? 1 : -1;
        const int next = std::clamp(self->activeSlideIdx_ + dir, 0, static_cast<int>(self->activeSlides_.size()) - 1);
        if (next != self->activeSlideIdx_) {
            self->activeSlideIdx_ = next;
            self->slideSpring_.target = static_cast<float>(next);
            self->UpdateSpringTargets();
            gtk_widget_queue_draw(self->drawingArea_);
        }
        return TRUE;
    }
    return FALSE;
}

gboolean NotchApp::OnKeyPressed(GtkEventControllerKey* /*ctrl*/,
                                guint keyval,
                                guint /*keycode*/,
                                GdkModifierType state,
                                gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);

    if (self->launcherOpen_) {
        if (keyval == GDK_KEY_Escape) {
            self->CloseLauncher();
            return TRUE;
        }
        if (keyval == GDK_KEY_Down) {
            if (!self->launcherResults_.empty()) {
                self->launcherSel_ = (self->launcherSel_ + 1) % static_cast<int>(self->launcherResults_.size());
                gtk_widget_queue_draw(self->drawingArea_);
            }
            return TRUE;
        }
        if (keyval == GDK_KEY_Up) {
            if (!self->launcherResults_.empty()) {
                self->launcherSel_ = (self->launcherSel_ - 1 + static_cast<int>(self->launcherResults_.size())) %
                                     static_cast<int>(self->launcherResults_.size());
                gtk_widget_queue_draw(self->drawingArea_);
            }
            return TRUE;
        }
        if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
            if (self->launcherSel_ >= 0 && self->launcherSel_ < static_cast<int>(self->launcherResults_.size())) {
                self->ExecuteLauncherItem(self->launcherResults_[self->launcherSel_]);
                return TRUE;
            }
            if (self->launcherCalcActive_ && !self->launcherAnswer_.empty()) {
                self->CopyToClipboard(self->launcherAnswer_);
                self->ShowToast("Copied " + self->launcherAnswer_);
                self->CloseLauncher();
                return TRUE;
            }
            return TRUE;
        }
        if (keyval == GDK_KEY_BackSpace) {
            if (!self->launcherQuery_.empty()) {
                // Erase last UTF-8 character cleanly.
                size_t i = self->launcherQuery_.size();
                while (i > 0 && (static_cast<unsigned char>(self->launcherQuery_[i - 1]) & 0xC0) == 0x80) --i;
                if (i > 0) --i;
                self->launcherQuery_.resize(i);
                self->RefreshLauncherResults();
            }
            return TRUE;
        }
        if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) == 0) {
            const guint32 uc = gdk_keyval_to_unicode(keyval);
            if (uc >= 32) {
                char utf8[8];
                const int len = g_unichar_to_utf8(uc, utf8);
                if (len > 0) {
                    self->launcherQuery_.append(utf8, static_cast<size_t>(len));
                    self->RefreshLauncherResults();
                    return TRUE;
                }
            }
        }
        return TRUE;
    }

    const std::string curSlide = (self->activeSlideIdx_ < static_cast<int>(self->activeSlides_.size()))
                                     ? self->activeSlides_[self->activeSlideIdx_]
                                     : "";
    if (keyval == GDK_KEY_Escape) {
        if (self->expanded_ && curSlide == "clock" && self->timer_.IsEditing()) {
            self->timer_.CancelDigitInput();
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
        if (self->notifOpen_) {
            self->notifOpen_ = false;
            self->UpdateSpringTargets();
            gtk_widget_queue_draw(self->drawingArea_);
        } else {
            self->SetExpanded(false);
        }
        return TRUE;
    }

    // Timer direct digit input on Clock slide
    if (self->expanded_ && curSlide == "clock") {
        if (keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9) {
            self->timer_.InputDigit(static_cast<int>(keyval - GDK_KEY_0));
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
        if (keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9) {
            self->timer_.InputDigit(static_cast<int>(keyval - GDK_KEY_KP_0));
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
        if (keyval == GDK_KEY_BackSpace && self->timer_.IsEditing()) {
            self->timer_.BackspaceDigit();
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
        if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
            if (self->timer_.IsEditing()) {
                self->timer_.CommitDigitInput();
            } else {
                self->timer_.ToggleRun();
            }
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
    }

    if (self->expanded_ && !self->activeSlides_.empty()) {
        if (keyval == GDK_KEY_Left) {
            self->activeSlideIdx_ = std::max(0, self->activeSlideIdx_ - 1);
            self->slideSpring_.target = static_cast<float>(self->activeSlideIdx_);
            self->UpdateSpringTargets();
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
        if (keyval == GDK_KEY_Right) {
            self->activeSlideIdx_ = std::min(static_cast<int>(self->activeSlides_.size()) - 1, self->activeSlideIdx_ + 1);
            self->slideSpring_.target = static_cast<float>(self->activeSlideIdx_);
            self->UpdateSpringTargets();
            gtk_widget_queue_draw(self->drawingArea_);
            return TRUE;
        }
    }
    return FALSE;
}

GdkDragAction NotchApp::OnDropEnter(GtkDropTarget* /*target*/, double /*x*/, double /*y*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->isDragHover_ = true;
    self->SwitchToSlide("clipboard");
    self->clipboardSubTab_ = 0;
    self->SetExpanded(true);
    gtk_widget_queue_draw(self->drawingArea_);
    return GDK_ACTION_COPY;
}

void NotchApp::OnDropLeave(GtkDropTarget* /*target*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->isDragHover_ = false;
    gtk_widget_queue_draw(self->drawingArea_);
}

gboolean NotchApp::OnDrop(GtkDropTarget* /*target*/, const GValue* value, double /*x*/, double /*y*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->isDragHover_ = false;
    if (!G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST)) {
        return FALSE;
    }
    auto* fl = static_cast<GdkFileList*>(g_value_get_boxed(value));
    if (!fl) return FALSE;
    GSList* files = gdk_file_list_get_files(fl);
    int added = 0;
    for (GSList* it = files; it != nullptr; it = it->next) {
        auto* gf = G_FILE(it->data);
        if (!gf) continue;
        if (gchar* path = g_file_get_path(gf)) {
            if (self->shelf_.AddFile(path, false)) ++added;
            g_free(path);
        }
    }
    g_slist_free(files);
    if (added > 0) {
        self->SwitchToSlide("clipboard");
        self->clipboardSubTab_ = 0;
        self->SetExpanded(true);
        self->ShowToast("Staged " + std::to_string(added) + (added == 1 ? " item" : " items"));
    }
    gtk_widget_queue_draw(self->drawingArea_);
    return added > 0 ? TRUE : FALSE;
}

GdkContentProvider* NotchApp::OnDragPrepare(GtkDragSource* /*source*/, double x, double y, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    const HitRect* h = self->renderer_.HitTest(x, y);
    if (!h || h->id != HitId::ShelfItem) {
        return nullptr;
    }

    self->draggedShelfIds_.clear();
    const auto& sel = self->shelf_.Selected();
    if (sel.count(h->data) > 0) {
        for (uint32_t id : sel) self->draggedShelfIds_.push_back(id);
    } else {
        self->draggedShelfIds_.push_back(h->data);
    }

    GSList* list = nullptr;
    for (const auto& item : self->shelf_.Items()) {
        if (std::find(self->draggedShelfIds_.begin(), self->draggedShelfIds_.end(), item.id) !=
            self->draggedShelfIds_.end()) {
            list = g_slist_append(list, g_file_new_for_path(item.path.c_str()));
        }
    }
    if (!list) return nullptr;

    GdkFileList* fl = gdk_file_list_new_from_list(list);
    g_slist_free_full(list, g_object_unref);

    GValue val = G_VALUE_INIT;
    g_value_init(&val, GDK_TYPE_FILE_LIST);
    g_value_take_boxed(&val, fl);
    GdkContentProvider* provider = gdk_content_provider_new_for_value(&val);
    g_value_unset(&val);
    return provider;
}

void NotchApp::OnDragEnd(GtkDragSource* /*source*/, GdkDrag* drag, gboolean /*deleteData*/, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (drag && gdk_drag_get_selected_action(drag) != 0 && !self->draggedShelfIds_.empty()) {
        self->shelf_.RecordDropSuccess(self->draggedShelfIds_);
        gtk_widget_queue_draw(self->drawingArea_);
    }
    self->draggedShelfIds_.clear();
}

void NotchApp::OnClipboardChanged(GdkClipboard* clipboard, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (self->shelf_.ClipPaused() || !self->alive_ || !self->alive_->load()) return;
    auto* ctx = new ClipReadCtx{self, self->alive_};
    gdk_clipboard_read_text_async(clipboard, self->clipCancellable_, &NotchApp::OnClipboardTextRead, ctx);
}

void NotchApp::OnClipboardTextRead(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<ClipReadCtx> ctx(static_cast<ClipReadCtx*>(userData));
    GError* err = nullptr;
    gchar* text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!text) return;
    std::string s(text);
    g_free(text);
    if (!ctx->alive || !ctx->alive->load()) return;
    NotchApp* self = ctx->self;
    if (!s.empty() && s != self->lastClipText_) {
        self->lastClipText_ = s;
        self->shelf_.AddClipText(s, {}, self->config_.clipExcludeExes);
        if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
    }
}

void NotchApp::HandleHitClick(const HitRect& hit, double /*x*/, double /*y*/) {
    switch (hit.id) {
        case HitId::Pill:
            SetExpanded(true);
            break;
        case HitId::SlideDot:
            if (static_cast<int>(hit.data) < static_cast<int>(activeSlides_.size())) {
                activeSlideIdx_ = static_cast<int>(hit.data);
                slideSpring_.target = static_cast<float>(activeSlideIdx_);
                UpdateSpringTargets();
            }
            break;
        case HitId::UpdatePill:
            OpenUrl(updateUrl_.empty() ? kReleasesUrl : updateUrl_);
            break;
        case HitId::NotifBell:
            notifOpen_ = !notifOpen_;
            if (notifOpen_) notif_.MarkAllRead();
            UpdateSpringTargets();
            break;
        case HitId::NotifBack:
            notifOpen_ = false;
            UpdateSpringTargets();
            break;
        case HitId::NotifCloseBanner:
            notif_.DismissBanner();
            UpdateSpringTargets();
            break;
        case HitId::NotifDismiss:
            notif_.Remove(hit.data);
            notifScroll_ = std::clamp(notifScroll_, 0, MaxNotifScroll(notif_.Items().size()));
            break;
        case HitId::NotifClearAll:
            notif_.Clear();
            notifScroll_ = 0;
            break;
        case HitId::DndToggle:
            notif_.SetDnd(!notif_.IsDnd());
            UpdateSpringTargets();
            break;
        case HitId::SettingsBtn:
            OpenSettingsApp();
            break;

        // Music
        case HitId::PlayPause:
            media_.PlayPause();
            break;
        case HitId::Prev:
            media_.Previous();
            break;
        case HitId::Next:
            media_.Next();
            break;
        case HitId::Shuffle:
            media_.ToggleShuffle();
            break;
        case HitId::Loop:
            media_.CycleLoop();
            break;
        case HitId::LyricsToggle:
            showLyricsPanel_ = !showLyricsPanel_;
            if (showLyricsPanel_) FetchLyricsIfNeeded(lyrics_.empty());
            UpdateSpringTargets();
            break;
        case HitId::RaisePlayer:
            media_.Raise();
            break;
        case HitId::CyclePlayer:
            media_.NextPlayer();
            break;

        // Clock / Timer
        case HitId::ModeTimer:
            timer_.SetMode(TimerMode::Timer);
            break;
        case HitId::ModeStopwatch:
            timer_.SetMode(TimerMode::Stopwatch);
            break;
        case HitId::ModeFocus:
            timer_.SetMode(TimerMode::Focus);
            break;
        case HitId::Preset5:
            timer_.SetPresetMinutes(5);
            break;
        case HitId::Preset15:
            timer_.SetPresetMinutes(15);
            break;
        case HitId::Preset25:
            timer_.SetPresetMinutes(25);
            break;
        case HitId::AddMin:
            timer_.AddMinute();
            break;
        case HitId::TimerRun:
            timer_.ToggleRun();
            break;
        case HitId::TimerReset:
            timer_.Reset();
            break;
        case HitId::DismissAlert:
            timer_.DismissAlert();
            UpdateSpringTargets();
            break;

        // Files & Clipboard
        case HitId::SubTabFiles:
            clipboardSubTab_ = 0;
            break;
        case HitId::SubTabClips:
            clipboardSubTab_ = 1;
            break;
        case HitId::ShelfItem:
            shelf_.ToggleSelect(hit.data);
            break;
        case HitId::ShelfRemove:
            shelf_.Remove(hit.data);
            shelfScroll_ = std::clamp(shelfScroll_, 0, MaxShelfScroll(shelf_.Items().size()));
            break;
        case HitId::ShelfZip: {
            std::vector<uint32_t> selIds;
            const auto& sel = shelf_.Selected();
            if (!sel.empty()) {
                for (const auto& item : shelf_.Items()) {
                    if (sel.count(item.id) > 0) {
                        selIds.push_back(item.id);
                    }
                }
            }
            const std::string zip = shelf_.CreateZip("", selIds);
            if (!zip.empty()) {
                shelf_.ClearSelection();
                ShowToast("Created zip archive");
            } else {
                ShowToast("Zip failed");
            }
            break;
        }
        case HitId::ShelfClear:
            shelf_.ClearShelf();
            shelfScroll_ = 0;
            break;
        case HitId::ClipItem:
            for (const auto& c : shelf_.Clips()) {
                if (c.id == hit.data) {
                    CopyToClipboard(c.text);
                    ShowToast("Copied to clipboard");
                    break;
                }
            }
            break;
        case HitId::ClipPin:
            shelf_.TogglePin(hit.data);
            break;
        case HitId::ClipDelete:
            shelf_.DeleteClip(hit.data);
            clipScroll_ = std::clamp(clipScroll_, 0, MaxClipScroll(shelf_.Clips().size()));
            break;
        case HitId::ClipPause:
            shelf_.SetClipPaused(!shelf_.ClipPaused());
            break;
        case HitId::ClipClear:
            shelf_.ClearClips();
            clipScroll_ = 0;
            break;

        // Controls
        case HitId::MuteToggle:
            EnqueueSysAction([this](SysInfo& sys) {
                sys.ToggleMute();
                AudioState a = sys.GetAudioState();
                PostToMain([this, a]() {
                    audio_ = a;
                    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
                });
            });
            break;
        case HitId::MicToggle:
            EnqueueSysAction([this](SysInfo& sys) {
                sys.ToggleMicMute();
                AudioState a = sys.GetAudioState();
                PostToMain([this, a]() {
                    audio_ = a;
                    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
                });
            });
            break;
        case HitId::WifiToggle:
            EnqueueSysAction([this](SysInfo& sys) {
                sys.ToggleWifi();
                RadioState r = sys.GetRadioState();
                PostToMain([this, r]() {
                    radios_ = r;
                    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
                });
            });
            break;
        case HitId::BtToggle:
            EnqueueSysAction([this](SysInfo& sys) {
                sys.ToggleBluetooth();
                RadioState r = sys.GetRadioState();
                PostToMain([this, r]() {
                    radios_ = r;
                    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
                });
            });
            break;
        case HitId::LockBtn:
            EnqueueSysAction([](SysInfo& sys) { (void)sys.RunPowerCommand(kCmdLock); });
            SetExpanded(false);
            break;

        // Launcher
        case HitId::LauncherRow:
            if (hit.data < launcherResults_.size()) {
                ExecuteLauncherItem(launcherResults_[hit.data]);
            }
            break;

        default:
            break;
    }
    gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::HandleSliderDrag(HitId id, double x) {
    const HitRect* h = renderer_.FindHit(id);
    if (!h || h->w <= 1.0) return;
    const double frac = std::clamp((x - h->x) / h->w, 0.0, 1.0);

    if (id == HitId::SeekBar && media_.State().durationMs > 0) {
        media_.SeekToMs(static_cast<int64_t>(frac * static_cast<double>(media_.State().durationMs)));
    } else if (id == HitId::VolSlider) {
        const int pct = static_cast<int>(std::lround(frac * 100.0));
        if (pct != audio_.volumePct || audio_.muted != (pct == 0)) {
            audio_.volumePct = pct;
            audio_.muted = (pct == 0);
            {
                std::lock_guard<std::mutex> lock(sysMtx_);
                if (!sysStop_) pendingVolPct_ = pct;
            }
            sysCv_.notify_one();
        }
    } else if (id == HitId::BrightSlider) {
        if (brightnessPct_ < 0) return;
        const int pct = std::clamp(static_cast<int>(std::lround(frac * 100.0)), 5, 100);
        if (pct != brightnessPct_) {
            brightnessPct_ = pct;
            {
                std::lock_guard<std::mutex> lock(sysMtx_);
                if (!sysStop_) pendingBrightPct_ = pct;
            }
            sysCv_.notify_one();
        }
    }
    gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::UpdateAlbumArt(const MediaState& st) {
    if (!st.artPath.empty()) {
        requestedArtUrl_.clear();
        if (st.artPath != loadedArtPath_) {
            LoadAlbumArt(st.artPath, false);
        }
        return;
    }

    const bool isRemote = (st.artUrl.rfind("https://", 0) == 0 || st.artUrl.rfind("http://", 0) == 0);
    if (!isRemote) {
        requestedArtUrl_.clear();
        if (!loadedArtPath_.empty()) {
            ClearAlbumArt();
        }
        return;
    }

    if (st.artUrl == requestedArtUrl_) return;
    requestedArtUrl_ = st.artUrl;
    const std::string url = st.artUrl;
    const std::string dest = FileShelf::TempDir() + "/art_" +
                             std::to_string(std::hash<std::string>{}(url)) + ".img";
    http_.DownloadToFileAsync(url, dest, [this, url, dest](bool ok) {
        PostToMain([this, url, dest, ok]() {
            if (url != requestedArtUrl_) {
                if (dest != downloadedArtPath_) {
                    std::error_code ec;
                    std::filesystem::remove(dest, ec);
                }
                return;
            }
            if (!ok) {
                ClearAlbumArt();
            } else {
                LoadAlbumArt(dest, true);
            }
            if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
        });
    });
}

void NotchApp::LoadAlbumArt(const std::string& path, bool isTemp) {
    std::string oldTemp = std::move(downloadedArtPath_);
    downloadedArtPath_.clear();
    ClearAlbumArt();
    if (!oldTemp.empty() && oldTemp != path) {
        std::error_code ec;
        std::filesystem::remove(oldTemp, ec);
    }

    loadedArtPath_ = path;
    if (path.empty() || !std::filesystem::exists(path)) return;

    GError* err = nullptr;
    GdkTexture* tex = gdk_texture_new_from_filename(path.c_str(), &err);
    if (err || !tex) {
        if (err) g_error_free(err);
        if (isTemp) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
        return;
    }
    const int w = gdk_texture_get_width(tex);
    const int h = gdk_texture_get_height(tex);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        g_object_unref(tex);
        if (isTemp) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
        return;
    }
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surf);
        g_object_unref(tex);
        if (isTemp) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
        return;
    }
    cairo_surface_flush(surf);
    gdk_texture_download(tex, cairo_image_surface_get_data(surf),
                         static_cast<gsize>(cairo_image_surface_get_stride(surf)));
    cairo_surface_mark_dirty(surf);
    g_object_unref(tex);

    // Sample dominant ambient color (skip very dark/very bright pixels).
    const unsigned char* data = cairo_image_surface_get_data(surf);
    const int stride = cairo_image_surface_get_stride(surf);
    double sr = 0.0, sg = 0.0, sb = 0.0;
    int count = 0;
    const int stepX = std::max(1, w / 24);
    const int stepY = std::max(1, h / 24);
    for (int py = 0; py < h; py += stepY) {
        const unsigned char* row = data + py * stride;
        for (int px = 0; px < w; px += stepX) {
            const double b = row[px * 4 + 0] / 255.0;
            const double g = row[px * 4 + 1] / 255.0;
            const double r = row[px * 4 + 2] / 255.0;
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            if (lum > 0.14 && lum < 0.88) {
                sr += r;
                sg += g;
                sb += b;
                ++count;
            }
        }
    }
    if (count > 0) {
        artR_ = sr / count;
        artG_ = sg / count;
        artB_ = sb / count;
        artColorValid_ = true;
    }
    if (isTemp) {
        downloadedArtPath_ = path;
    }
    albumArt_ = surf;
}

void NotchApp::ClearAlbumArt() {
    if (albumArt_) {
        cairo_surface_destroy(albumArt_);
        albumArt_ = nullptr;
    }
    loadedArtPath_.clear();
    artColorValid_ = false;
    if (!downloadedArtPath_.empty()) {
        std::error_code ec;
        std::filesystem::remove(downloadedArtPath_, ec);
        downloadedArtPath_.clear();
    }
}

void NotchApp::FetchLyricsIfNeeded(bool force) {
    const MediaState& ms = media_.State();
    if (!ms.active || ms.title.empty()) {
        lyrics_.clear();
        lastLyricsKey_.clear();
        lyricsLoading_ = false;
        lyricsError_.clear();
        return;
    }
    if (!force && !showLyricsPanel_ && !config_.showLyricsOnMinimizedDock) {
        return;
    }
    const std::string key = ms.artist + "|" + ms.title;
    if (key == lastLyricsKey_ && (!force || lyricsLoading_)) return;

    lastLyricsKey_ = key;
    lyrics_.clear();
    lyricsSynced_ = false;
    lyricsError_.clear();
    lyricsLoading_ = true;

    const int durSec = static_cast<int>(ms.durationMs / 1000);
    http_.FetchLyricsAsync(
        ms.artist,
        ms.title,
        durSec,
        [this, key](std::string lrc, bool synced, bool ok) {
            PostToMain([this, key, lrc = std::move(lrc), synced, ok]() {
                if (key != lastLyricsKey_) return;
                lyricsLoading_ = false;
                if (!ok || lrc.empty()) {
                    lyrics_.clear();
                    lyricsError_ = "No lyrics found";
                } else if (synced) {
                    lyrics_ = ParseLrc(lrc);
                    lyricsSynced_ = !lyrics_.empty();
                } else {
                    lyrics_.clear();
                    lyricsSynced_ = false;
                    size_t start = 0;
                    while (start < lrc.size()) {
                        const size_t nl = lrc.find('\n', start);
                        const std::string line = (nl == std::string::npos)
                                                     ? lrc.substr(start)
                                                     : lrc.substr(start, nl - start);
                        if (!line.empty()) lyrics_.push_back({0, line});
                        if (nl == std::string::npos) break;
                        start = nl + 1;
                    }
                }
                UpdateSpringTargets();
                if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
            });
        });
}

void NotchApp::StartSysWorker() {
    if (sysWorker_.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(sysMtx_);
        sysStop_ = false;
    }
    sysWorker_ = std::thread([this] { SysWorkerLoop(); });
}

void NotchApp::StopSysWorker() {
    {
        std::lock_guard<std::mutex> lock(sysMtx_);
        sysStop_ = true;
        sysRefreshPending_ = false;
        pendingVolPct_ = -1;
        pendingBrightPct_ = -1;
        sysActions_.clear();
    }
    sysCv_.notify_all();
    if (sysWorker_.joinable()) {
        sysWorker_.join();
    }
}

void NotchApp::EnqueueSysAction(std::function<void(SysInfo&)> fn) {
    if (!fn) return;
    {
        std::lock_guard<std::mutex> lock(sysMtx_);
        if (sysStop_) return;
        if (sysActions_.size() >= 16) {
            sysActions_.pop_front();
        }
        sysActions_.push_back(std::move(fn));
    }
    sysCv_.notify_one();
}

void NotchApp::SysWorkerLoop() {
    for (;;) {
        int vol = -1;
        int bright = -1;
        std::function<void(SysInfo&)> action;
        bool doRefresh = false;
        {
            std::unique_lock<std::mutex> lock(sysMtx_);
            sysCv_.wait(lock, [this] {
                return sysStop_ || pendingVolPct_ >= 0 || pendingBrightPct_ >= 0 ||
                       !sysActions_.empty() || sysRefreshPending_;
            });
            if (sysStop_) return;
            if (pendingVolPct_ >= 0) {
                vol = pendingVolPct_;
                pendingVolPct_ = -1;
            }
            if (pendingBrightPct_ >= 0) {
                bright = pendingBrightPct_;
                pendingBrightPct_ = -1;
            }
            if (!sysActions_.empty()) {
                action = std::move(sysActions_.front());
                sysActions_.pop_front();
            }
            if (sysRefreshPending_) {
                doRefresh = true;
                sysRefreshPending_ = false;
            }
        }

        if (vol >= 0) {
            sysInfo_.SetVolumePercent(vol);
        }
        if (bright >= 0) {
            sysInfo_.SetBrightnessPercent(bright);
        }
        if (action) {
            action(sysInfo_);
        }
        if (doRefresh) {
            SysInfoSnapshot snap;
            snap.cpuPct = sysInfo_.CpuPercent();
            snap.ramPct = sysInfo_.RamPercent();
            snap.battery = sysInfo_.BatteryStatus();
            snap.brightnessPct = sysInfo_.BrightnessPercent();
            snap.audio = sysInfo_.GetAudioState();
            snap.radios = sysInfo_.GetRadioState();
            std::lock_guard<std::mutex> lock(sysMtx_);
            if (!sysStop_) {
                PostToMain([this, snap = std::move(snap)]() {
                    cpuPct_ = snap.cpuPct;
                    ramPct_ = snap.ramPct;
                    battery_ = snap.battery;
                    brightnessPct_ = snap.brightnessPct;
                    audio_ = snap.audio;
                    radios_ = snap.radios;
                    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
                });
            }
        }
    }
}

void NotchApp::RefreshSysInfo() {
    {
        std::lock_guard<std::mutex> lock(sysMtx_);
        if (sysStop_) return;
        sysRefreshPending_ = true;
    }
    sysCv_.notify_one();
}

bool NotchApp::IsMediaStale(int64_t nowUs) const {
    const MediaState& ms = media_.State();
    if (!ms.active || ms.playing || config_.mediaStaleMin <= 0 || ms.lastActivityUs <= 0) {
        return false;
    }
    return (nowUs - ms.lastActivityUs) >= static_cast<int64_t>(config_.mediaStaleMin) * 60LL * 1000000LL;
}

void NotchApp::RefreshFileIndex() {
    if (stopFileScan_.load()) return;
    if (fileScanBusy_.exchange(true)) {
        fileScanPending_.store(true);
        return;
    }
    if (fileScanThread_.joinable()) {
        fileScanThread_.join();
    }
    indexedSearchFolders_ = config_.searchFolders;
    const std::vector<std::string> folders = indexedSearchFolders_;
    fileScanThread_ = std::thread([this, folders]() {
        launcher_.ScanFiles(folders, 25000, 6, &stopFileScan_);
        fileScanBusy_.store(false);
        if (!stopFileScan_.load() && fileScanPending_.exchange(false)) {
            PostToMain([this]() { RefreshFileIndex(); });
        }
    });
}

void NotchApp::ReloadConfig() {
    config_.Load();
    activeSlides_ = config_.EnabledSlides();
    if (activeSlides_.empty()) {
        activeSlides_ = {"clipboard", "music", "clock", "controls"};
    }
    activeSlideIdx_ = std::clamp(activeSlideIdx_, 0, static_cast<int>(activeSlides_.size()) - 1);
    slideSpring_.target = static_cast<float>(activeSlideIdx_);

    shelf_.SetDropLimit(config_.autoCleanAfterDrops);
    timer_.ConfigureFocus(config_.focusWorkMin, config_.focusBreakMin, config_.focusLongMin);
    notif_.SetListenEnabled(config_.notifListen);
    notif_.SetRules(config_.notifRules);
    launcher_.SetWebPrefixes(config_.webPrefixes);
    if (config_.searchFolders != indexedSearchFolders_) {
        RefreshFileIndex();
    }

    ApplyLayerShellAndMonitor();
    FetchLyricsIfNeeded(false);
    UpdateSpringTargets();
    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::ShowToast(const std::string& msg, int durationMs) {
    statusToast_ = msg;
    toastUntilUs_ = g_get_monotonic_time() + static_cast<int64_t>(durationMs) * 1000LL;
    UpdateSpringTargets();
    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::OpenLauncher() {
    notifOpen_ = false;
    launcherOpen_ = true;
    expanded_ = true;
    launcherQuery_.clear();
    launcherSel_ = 0;
    RefreshLauncherResults();
    UpdateKeyboardMode();
    UpdateSpringTargets();
    if (window_) gtk_window_present(GTK_WINDOW(window_));
    if (drawingArea_) {
        gtk_widget_grab_focus(drawingArea_);
        gtk_widget_queue_draw(drawingArea_);
    }
}

void NotchApp::CloseLauncher() {
    launcherOpen_ = false;
    launcherQuery_.clear();
    launcherCalcActive_ = false;
    launcherAnswer_.clear();
    UpdateKeyboardMode();
    UpdateSpringTargets();
    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::RefreshLauncherResults() {
    launcherCalcActive_ = false;
    launcherAnswer_.clear();
    if (launcherQuery_.empty()) {
        launcherResults_ = launcher_.DefaultItems(config_.launcherRecent, config_.launcherPins);
    } else {
        std::string res;
        std::string pretty;
        if (EvalCalcOrUnit(launcherQuery_, res, pretty)) {
            launcherCalcActive_ = true;
            launcherAnswer_ = res;
        }
        launcherResults_ = launcher_.Search(launcherQuery_, config_.launcherRecent, config_.launcherPins, 8);
    }
    launcherSel_ = 0;
    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::ExecuteLauncherItem(const LItem& item) {
    if (item.kind == LKind::Calc) {
        CopyToClipboard(item.target.empty() ? item.title : item.target);
        ShowToast("Copied result");
        CloseLauncher();
        return;
    }
    if (item.kind == LKind::Web || item.kind == LKind::File) {
        OpenUrl(item.target);
        CloseLauncher();
        return;
    }
    if (item.kind == LKind::Command || item.kind == LKind::Power) {
        HandleCommand(item.cmd, item.num);
        CloseLauncher();
        return;
    }
    if (item.kind == LKind::App) {
        std::string cmd = LauncherCore::StripExecFieldCodes(item.target);
        if (!cmd.empty()) {
            if (item.terminal) {
                const std::string term = DetectTerminalPrefix();
                if (!term.empty()) cmd = term + cmd;
            }
            GError* err = nullptr;
            g_spawn_command_line_async(cmd.c_str(), &err);
            if (err) g_error_free(err);

            // Track recent app
            auto& rec = config_.launcherRecent;
            rec.erase(std::remove(rec.begin(), rec.end(), item.target), rec.end());
            rec.insert(rec.begin(), item.target);
            if (rec.size() > 30) rec.resize(30);
            config_.Save();
        }
        CloseLauncher();
    }
}

void NotchApp::HandleCommand(int lcmd, double num) {
    switch (lcmd) {
        case kCmdPlayPause: media_.PlayPause(); break;
        case kCmdNext: media_.Next(); break;
        case kCmdPrev: media_.Previous(); break;
        case kCmdMuteMic:
            EnqueueSysAction([this](SysInfo& sys) {
                sys.ToggleMicMute();
                AudioState a = sys.GetAudioState();
                PostToMain([this, a]() {
                    audio_ = a;
                    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
                });
            });
            break;
        case kCmdDnd: notif_.SetDnd(!notif_.IsDnd()); break;
        case kCmdLyrics:
            showLyricsPanel_ = !showLyricsPanel_;
            if (showLyricsPanel_) FetchLyricsIfNeeded(lyrics_.empty());
            SwitchToSlide("music");
            SetExpanded(true);
            break;
        case kCmdHide: SetVisible(!visible_); break;
        case kCmdTimer:
            if (num > 0.0) {
                timer_.StartDurationMs(static_cast<int64_t>(num));
            } else {
                timer_.SetMode(TimerMode::Timer);
            }
            SwitchToSlide("clock");
            SetExpanded(true);
            break;
        case kCmdStopwatch:
            timer_.SetMode(TimerMode::Stopwatch);
            SwitchToSlide("clock");
            SetExpanded(true);
            break;
        case kCmdFocus:
            timer_.SetMode(TimerMode::Focus);
            SwitchToSlide("clock");
            SetExpanded(true);
            break;
        case kCmdLock:
        case kCmdSleep:
        case kCmdRestart:
        case kCmdShutdown:
            EnqueueSysAction([lcmd](SysInfo& sys) { (void)sys.RunPowerCommand(lcmd); });
            break;
        default:
            break;
    }
}

void NotchApp::SwitchToSlide(const std::string& id) {
    for (size_t i = 0; i < activeSlides_.size(); ++i) {
        if (activeSlides_[i] == id) {
            activeSlideIdx_ = static_cast<int>(i);
            slideSpring_.target = static_cast<float>(activeSlideIdx_);
            return;
        }
    }
}

void NotchApp::SetExpanded(bool expand) {
    expanded_ = expand;
    if (!expand) {
        launcherOpen_ = false;
        notifOpen_ = false;
        timer_.CancelDigitInput();
    }
    UpdateKeyboardMode();
    UpdateSpringTargets();
    if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
}

void NotchApp::SetVisible(bool visible) {
    visible_ = visible;
    if (window_) gtk_widget_set_visible(window_, visible ? TRUE : FALSE);
}

void NotchApp::OpenSettingsApp() {
    gchar* found = g_find_program_in_path("mydock-control");
    std::string bin = found ? std::string(found) : std::string();
    if (found) g_free(found);
    if (bin.empty()) {
        const std::string sib = SelfDir() + "/mydock-control";
        if (std::filesystem::exists(sib)) bin = sib;
    }
    if (bin.empty()) {
        ShowToast("mydock-control not found");
        return;
    }
    GError* err = nullptr;
    gchar* argv[] = {const_cast<gchar*>(bin.c_str()), nullptr};
    g_spawn_async(nullptr, argv, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, &err);
    if (err) g_error_free(err);
}

void NotchApp::TriggerUpdateCheck(bool manual) {
    http_.CheckLatestReleaseAsync([this, manual](ReleaseInfo info) {
        PostToMain([this, manual, info = std::move(info)]() {
            config_.lastUpdateDay = CurrentEpochDay();
            if (!info.ok) {
                if (manual) ShowToast("Update check failed");
                return;
            }
            if (IsNewerVersion(info.tagName)) {
                updateAvailable_ = true;
                updateTag_ = info.tagName;
                updateUrl_ = info.htmlUrl;
                config_.updateSeen = info.tagName;
                config_.Save();
                notif_.PushLocal("mydock", "Update available: " + info.tagName,
                                 "Open the notch or run your package manager to update.", 1);
                if (manual) ShowToast("Update available: " + info.tagName, 2600);
            } else {
                updateAvailable_ = false;
                updateTag_.clear();
                updateUrl_.clear();
                config_.updateSeen.clear();
                config_.Save();
                if (manual) ShowToast("Up to date (v" + std::string(kVersion) + ")");
            }
            UpdateSpringTargets();
            if (drawingArea_) gtk_widget_queue_draw(drawingArea_);
        });
    });
}

void NotchApp::OpenUrl(const std::string& url) {
    if (url.empty()) return;
    std::string uri = url;
    if (uri.find("://") == std::string::npos && std::filesystem::exists(uri)) {
        if (gchar* u = g_filename_to_uri(uri.c_str(), nullptr, nullptr)) {
            uri = u;
            g_free(u);
        }
    }
    GError* err = nullptr;
    if (!g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &err)) {
        if (err) g_error_free(err);
        const std::string cmd = "xdg-open " + ShellQuote(uri);
        g_spawn_command_line_async(cmd.c_str(), nullptr);
    }
}

void NotchApp::CopyToClipboard(const std::string& text) {
    if (!clipboard_) return;
    lastClipText_ = text;
    gdk_clipboard_set_text(clipboard_, text.c_str());
}

void NotchApp::PostToMain(std::function<void()> fn) {
    auto* task = new IdleTask{alive_, std::move(fn)};
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, &NotchApp::OnIdleDispatch, task, nullptr);
}

gboolean NotchApp::OnIdleDispatch(gpointer userData) {
    auto* task = static_cast<IdleTask*>(userData);
    if (task->alive && task->alive->load() && task->fn) {
        task->fn();
    }
    delete task;
    return G_SOURCE_REMOVE;
}

void NotchApp::OnActionLauncher(GSimpleAction*, GVariant*, gpointer userData) {
    static_cast<NotchApp*>(userData)->OpenLauncher();
}
void NotchApp::OnActionClipboard(GSimpleAction*, GVariant*, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->SwitchToSlide("clipboard");
    self->clipboardSubTab_ = 1;
    self->SetExpanded(true);
}
void NotchApp::OnActionSettings(GSimpleAction*, GVariant*, gpointer userData) {
    static_cast<NotchApp*>(userData)->OpenSettingsApp();
}
void NotchApp::OnActionDnd(GSimpleAction*, GVariant*, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->notif_.SetDnd(!self->notif_.IsDnd());
    self->UpdateSpringTargets();
    if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
}
void NotchApp::OnActionDnd30(GSimpleAction*, GVariant*, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->notif_.SetDnd(true, 30);
    self->ShowToast("DND on for 30 min");
    self->UpdateSpringTargets();
    if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
}
void NotchApp::OnActionDnd60(GSimpleAction*, GVariant*, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    self->notif_.SetDnd(true, 60);
    self->ShowToast("DND on for 1 hour");
    self->UpdateSpringTargets();
    if (self->drawingArea_) gtk_widget_queue_draw(self->drawingArea_);
}
void NotchApp::OnActionUpdate(GSimpleAction*, GVariant*, gpointer userData) {
    static_cast<NotchApp*>(userData)->TriggerUpdateCheck(true);
}
void NotchApp::OnActionHide(GSimpleAction*, GVariant*, gpointer userData) {
    static_cast<NotchApp*>(userData)->SetVisible(false);
}
void NotchApp::OnActionQuit(GSimpleAction*, GVariant*, gpointer userData) {
    auto* self = static_cast<NotchApp*>(userData);
    if (self->app_) g_application_quit(G_APPLICATION(self->app_));
}

}  // namespace mydock::linux_app
