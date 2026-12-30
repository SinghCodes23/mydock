#pragma once

#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace mydock::linux_app {

enum class LKind { App, File, Calc, Web, Command, Power };

enum LCmd {
    kCmdNone = 0,
    kCmdPlayPause,
    kCmdNext,
    kCmdPrev,
    kCmdMuteMic,
    kCmdDnd,
    kCmdLyrics,
    kCmdHide,
    kCmdTimer,
    kCmdStopwatch,
    kCmdFocus,
    kCmdLock,
    kCmdSleep,
    kCmdRestart,
    kCmdShutdown,
};

struct LItem {
    LKind kind = LKind::App;
    std::string title;
    std::string sub;
    std::string target;
    std::string icon;
    std::string tag;
    int cmd = 0;
    double num = 0.0;
    bool terminal = false;
    int score = 0;
};

struct DesktopApp {
    std::string name;
    std::string exec;
    std::string icon;
    std::string keywords;
    std::string desktopFile;
    bool terminal = false;
};

int FuzzyScore(std::string_view candidate, std::string_view query);
bool EvalCalcOrUnit(std::string_view query, std::string& result, std::string& pretty);

class LauncherCore {
public:
    LauncherCore();

    void ScanDesktopEntries(const std::vector<std::string>& extraDirs = {});
    void ScanFiles(const std::vector<std::string>& folders,
                   size_t maxEntries = 25000,
                   int maxDepth = 6,
                   const std::atomic<bool>* cancel = nullptr);
    size_t IndexedFileCount() const;
    static std::vector<std::string> DefaultSearchFolders();
    void SetWebPrefixes(const std::vector<std::string>& custom);
    std::vector<LItem> Search(std::string_view query,
                              const std::vector<std::string>& recent = {},
                              const std::vector<std::string>& pins = {},
                              size_t maxResults = 8) const;
    std::vector<LItem> DefaultItems(const std::vector<std::string>& recent,
                                    const std::vector<std::string>& pins) const;
    static std::string StripExecFieldCodes(std::string_view exec);

private:
    struct WebPrefix {
        std::string key;
        std::string label;
        std::string url;
    };

    struct IndexedFile {
        std::string name;
        std::string lowerName;
        std::string path;
        std::string parent;
        bool isDir = false;
    };

    std::vector<DesktopApp> apps_;
    std::vector<WebPrefix> webPrefixes_;
    mutable std::mutex fileMtx_;
    std::vector<IndexedFile> files_;
};

}  // namespace mydock::linux_app
