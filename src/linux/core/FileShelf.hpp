#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace mydock::linux_app {

struct ShelfItem {
    uint32_t id = 0;
    std::string path;
    std::string name;
    uint64_t sizeBytes = 0;
    int dropsLeft = 3;
    bool isDir = false;
    bool isZip = false;
    bool isTemp = false;
};

struct ClipEntry {
    uint32_t id = 0;
    std::string text;
    std::string sourceApp;
    bool pinned = false;
    int64_t timestamp = 0;
};

class FileShelf {
public:
    static constexpr size_t kMaxItems = 256;
    static constexpr size_t kClipSlots = 20;
    static constexpr size_t kClipMaxPinned = 10;
    static constexpr size_t kClipMaxChars = 20000;

    FileShelf() = default;
    ~FileShelf();
    FileShelf(const FileShelf&) = delete;
    FileShelf& operator=(const FileShelf&) = delete;

    static std::string TempDir();
    static void PurgeStaleTemp();

    void SetDropLimit(int limit);
    bool AddFile(const std::string& path, bool isTemp = false);
    void Remove(uint32_t id);
    void RemoveSelected();
    void ClearShelf();
    void ToggleSelect(uint32_t id);
    void ClearSelection();
    void RecordDropSuccess(const std::vector<uint32_t>& ids);
    std::string CreateZip(const std::string& baseName, const std::vector<uint32_t>& ids = {});
    bool RenameZip(uint32_t id, const std::string& newBaseName);
    const std::vector<ShelfItem>& Items() const;
    const std::unordered_set<uint32_t>& Selected() const;

    bool AddClipText(const std::string& text, const std::string& sourceApp = {},
                     const std::vector<std::string>& excludeApps = {});
    void TogglePin(uint32_t id);
    void DeleteClip(uint32_t id);
    void ClearClips();
    void SetClipPaused(bool paused);
    bool ClipPaused() const;
    const std::vector<ClipEntry>& Clips() const;

private:
    size_t PinnedPrefix() const;
    void TrimClips();

    std::vector<ShelfItem> items_;
    std::unordered_set<uint32_t> selected_;
    uint32_t nextItemId_ = 1;
    int dropLimit_ = 3;

    std::vector<ClipEntry> clips_;
    uint32_t nextClipId_ = 1;
    bool clipPaused_ = false;
};

}  // namespace mydock::linux_app
