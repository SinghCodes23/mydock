#pragma once
// Shared by mydock.exe and mydock_control.exe.
#include <string>
#include <vector>

namespace mydock {

struct SlideEntry {
    std::wstring id;  // "music" | "controls" | "launcher" | "clock"  (the dock is never a slide: it opens when files are staged)
    bool enabled = true;
};

struct Config {
    // Behavior
    bool expandOnHover = true;
    int hoverDelayMs = 250;  // 100..500
    bool browserClickThrough = true;
    bool gameDormantMode = true;
    std::vector<std::wstring> browserExes;  // lowercase file names
    std::vector<std::wstring> mediaExes;    // fullscreen allowlist (video players)
    std::vector<std::wstring> gameExes;     // user-added games (dormant while foreground)

    // Slides (order = left-to-right scroll order; first enabled = Slide #1)
    std::vector<SlideEntry> slides;

    // Music / dock / hotkeys
    bool showLyricsOnMinimizedDock = false;
    int autoCleanAfterDrops = 3;  // a staged file leaves the dock after this many successful drag-outs; 0 = never
    bool showTimerOnMinimizedDock = false;
    std::wstring launcherHotkey = L"Alt+Space";
    std::wstring micMuteHotkey = L"Ctrl+Alt+M";
    std::wstring hideHotkey = L"Ctrl+Alt+I";       // hides / shows the whole notch
    std::wstring lyricsHotkey = L"Ctrl+Alt+L";     // lyrics on / off
    std::wstring clipboardHotkey = L"Ctrl+Alt+V";  // opens the clipboard slide
    std::vector<std::wstring> clipExcludeExes;      // lowercase file names: copies from these apps are never recorded

    // Appearance / placement
    int monitorIndex = 0;  // 0 = primary
    int offsetX = 0;       // DIPs, + = right of monitor center
    std::wstring theme = L"matte";  // "matte" | "albumTint"
    bool uiSounds = false;
    bool idleClock = true;   // the idle pill shows HH:MM (digits roll) instead of the name
    bool clock24h = true;
    int focusWorkMin = 25, focusBreakMin = 5, focusLongMin = 15;  // Focus (pomodoro) lengths
    int notifPreview = 0;       // banner text: 0 sender + message start, 1 sender only, 2 hidden (just the app logo)
    bool phoneLinkQuiet = true; // Phone Link's copies only ring the bell while a chat app is in front
    int mediaStaleMin = 10;   // minutes with everything paused before the Music slide steps aside (0 = never)
    bool notifListen = true;  // read other apps' notifications (needs the package identity; harmless without)
    std::vector<std::wstring> searchFolders;   // folders the launcher's file search covers (empty = Desktop, Documents, Downloads, Pictures, Videos, Music)
    std::vector<std::wstring> EffectiveSearchFolders() const;
    std::vector<std::wstring> webPrefixes;     // extra/overriding web shortcuts: "g=https://www.google.com/search?q={q}"
    std::vector<std::wstring> launcherLearn;   // what you typed -> what you launched: "count|night|morning|afternoon|evening|query|target"
    std::vector<std::wstring> launcherRecent;  // apps and files opened from the launcher, newest first (max 30)
    std::vector<std::wstring> launcherPins;    // apps pinned to the launcher's start view (shown before the recents)
    std::vector<std::wstring> notifRules;  // "app name=mute" or "app name=bell" (lowercase app display name)
    bool gameBoost = true;   // Game mode also switches Windows to Best performance (only while plugged in)
    bool updateCheck = true;      // look for a newer release about once a week (opens the Releases page, never installs by itself)
    int lastUpdateDay = 0;        // days since 1970 of the last check (the only thing remembered about it)
    std::wstring updateSeen;      // newest release tag found, e.g. "v1.1.0"
    bool trayIcon = true;    // always-present tray icon: Hide for now, Do Not Disturb, Quit

    Config();  // fills defaults (browser list, slide order)

    std::vector<std::wstring> EnabledSlides() const;

    // %AppData%\mydock\config.json
    static std::wstring Path();
    // Missing file => defaults are written and true is returned.
    // Unreadable / malformed file => false and *this is left untouched.
    bool Load();
    // Atomic (temp file + replace). Does not signal the event.
    bool Save() const;
};

inline constexpr const wchar_t* kConfigEventName = L"Local\\MyDockConfigChanged";

}  // namespace mydock
