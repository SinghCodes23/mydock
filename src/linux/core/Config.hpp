#pragma once

#include <string>
#include <vector>

namespace mydock::linux_app {

struct SlideEntry {
    std::string id;  // "clipboard" | "music" | "clock" | "controls"
    bool enabled = true;
};

struct Config {
    // Behavior
    bool expandOnHover = true;
    int hoverDelayMs = 250;
    bool browserClickThrough = true;
    bool gameDormantMode = true;
    std::vector<std::string> browserExes;
    std::vector<std::string> mediaExes;
    std::vector<std::string> gameExes;

    // Slides (left-to-right order)
    std::vector<SlideEntry> slides;

    // Music / shelf / hotkeys
    bool showLyricsOnMinimizedDock = false;
    int autoCleanAfterDrops = 3;
    bool showTimerOnMinimizedDock = false;
    std::string launcherHotkey = "Alt+Space";
    std::string micMuteHotkey = "Ctrl+Alt+M";
    std::string hideHotkey = "Ctrl+Alt+I";
    std::string lyricsHotkey = "Ctrl+Alt+L";
    std::string clipboardHotkey = "Ctrl+Alt+V";
    std::vector<std::string> clipExcludeExes;

    // Appearance / placement
    int monitorIndex = 0;
    int offsetX = 0;
    std::string theme = "matte";
    bool uiSounds = false;
    bool idleClock = true;
    bool clock24h = true;

    // Focus / notifications / media
    int focusWorkMin = 25;
    int focusBreakMin = 5;
    int focusLongMin = 15;
    int notifPreview = 0;
    int mediaStaleMin = 10;
    bool notifListen = true;

    // Launcher / rules
    std::vector<std::string> searchFolders;
    std::vector<std::string> webPrefixes;
    std::vector<std::string> launcherRecent;
    std::vector<std::string> launcherPins;
    std::vector<std::string> notifRules;

    // Updates / tray
    bool updateCheck = true;
    int lastUpdateDay = 0;
    std::string updateSeen;
    bool trayIcon = true;

    Config();

    std::vector<std::string> EnabledSlides() const;

    // $XDG_CONFIG_HOME/mydock/config.json or $HOME/.config/mydock/config.json
    static std::string Path();

    // Missing file writes defaults and returns true.
    // Unreadable or malformed JSON returns false and leaves *this untouched.
    bool Load(const std::string& overridePath = {});

    // Atomic write (temp file + fsync + rename).
    bool Save(const std::string& overridePath = {}) const;
};

}  // namespace mydock::linux_app
