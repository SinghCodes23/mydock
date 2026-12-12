#pragma once
// The launcher's brain: an app / recent-file index built off the UI thread, ranking, a small calculator with units,
// and the typed commands (music, timers, power ...). No drawing and no window code in here.
#include <windows.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mydock {

enum class LKind { App, File, Calc, Web, FileSearch, Command, Power, Clip };

// Command ids (LItem::cmd) for LKind::Command / LKind::Power.
enum LCmd {
    kCmdPlayPause = 1, kCmdNext, kCmdPrev, kCmdMuteApp, kCmdMuteMic, kCmdDnd, kCmdLyrics, kCmdHide,
    kCmdTimer, kCmdStopwatch, kCmdFocus, kCmdVolume, kCmdCalc,
    kCmdLock = 30, kCmdSleep, kCmdRestart, kCmdShutdown, kCmdSignOut,
    kCmdSetting = 60, kCmdRadioWifi, kCmdRadioBt, kCmdBrowseUp, kCmdCurrency, kCmdContentSearch,  // a Windows settings page / tool (target = what to open); Wi-Fi / Bluetooth on-off
};

struct LItem {
    LKind kind = LKind::App;
    std::wstring title, sub;
    std::wstring target;   // App/File: what to open. Web/FileSearch: the URL. Calc: the text to copy.
    int cmd = 0;
    double num = 0;        // timer ms, volume 0..1
    uint32_t clipId = 0;
    bool confirm = false;  // needs a second Enter (restart, shut down ...)
    int score = 0;
    bool isDir = false;    // File: a folder
    std::wstring tag;      // the small label on the right: App, Folder, File, Setting ...
};

// Fuzzy score of a lower-case name against a lower-case query (0 = no match).
int LauncherNameScore(const std::wstring& name, const std::wstring& q);

class Launcher {
public:
    ~Launcher() { Stop(); }
    // Starts the background scan (Start menu apps + recent files). Posts `msg` to `hwnd` when the index is ready.
    void StartIndex(HWND hwnd, UINT msg);
    void Stop();
    bool Ready() const { return ready_.load(); }
    bool Indexing() const { return busy_.load(); }
    ULONGLONG IndexedAt() const { return indexedAt_.load(); }

    // Ranks everything for `q` (not empty). `recent` = launched targets, newest first (they get a boost).
    void Search(const std::wstring& q, const std::vector<std::wstring>& recent, std::vector<LItem>& out) const;
    // An App item for a launched target, for the empty state's recent row. False when it is no longer installed.
    bool AppFor(const std::wstring& target, LItem& out) const;
    // Web shortcuts: "g cats" searches Google, "yt lofi" YouTube ... `custom` = config entries like "g=https://www.google.com/search?q={q}".
    static void SetWebPrefixes(const std::vector<std::wstring>& custom);
    static void PowerItems(std::vector<LItem>& out);  // Lock, Sleep, Restart, Shut down (the empty state's row)

private:
    struct Entry {
        std::wstring name, lname, target;
        bool recentFile = false;
    };
    struct Index {
        std::vector<Entry> apps, files;
    };
    void Run(HWND hwnd, UINT msg);
    std::thread th_;
    std::atomic<bool> ready_{false}, busy_{false};
    std::atomic<ULONGLONG> indexedAt_{0};
    mutable std::mutex mtx_;
    std::shared_ptr<const Index> idx_;
};

// "12*8", "(3+4)^2", "5km in miles", "20c in f". False when `q` is not a calculation.
bool LauncherCalc(const std::wstring& q, std::wstring& result, std::wstring& pretty, bool partial = false);

}  // namespace mydock
