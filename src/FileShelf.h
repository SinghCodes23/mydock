#pragma once
#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mydock {

// Messages posted by worker threads to the notch window (handled by FileShelf::HandleMessage).
inline constexpr UINT WM_SHELF_ZIPDONE = WM_APP + 11;   // wParam = ok, lParam = new std::wstring (zip path)
inline constexpr UINT WM_SHELF_SNIPFILE = WM_APP + 12;  // lParam = new std::wstring (screenshot path)
// Timer ids owned by the shelf (the window forwards WM_TIMER with these ids).
inline constexpr UINT_PTR IDT_SHELF_SNIP = 101;
inline constexpr UINT_PTR IDT_SHELF_CLEANUP = 102;

struct ShelfItem {
    uint32_t id = 0;
    std::wstring path;
    bool temp = false;          // created by mydock (zip / clipboard snip): lives in %TEMP%\mydock
    bool isDir = false;
    uint64_t size = 0;
    int drops = 0;              // successful drag-outs so far (the dock removes the tile after the limit)
    int iconPx = 0;
    std::vector<uint32_t> icon; // iconPx*iconPx premultiplied BGRA (a few KB per file)

    bool IsZip() const;
    std::wstring Name() const;  // file name only
};

// The File Dock model: staged *paths* (never contents), their cached icons, zip creation,
// drag-out, screen-snip staging and the 5-slot clipboard ring. No UI in here.
class FileShelf {
public:
    static constexpr size_t kMaxItems = 256;
    static constexpr size_t kClipSlots = 5;
    static constexpr size_t kClipMaxChars = 512;  // 1 KB of UTF-16

    struct SnipWatch;  // worker-thread state, defined in the .cpp

    FileShelf() = default;
    ~FileShelf();
    FileShelf(const FileShelf&) = delete;
    FileShelf& operator=(const FileShelf&) = delete;

    // `added` is true when new items appeared asynchronously (zip finished, snip staged).
    void Init(HWND notify, std::function<void(bool added)> onChanged);
    void Shutdown();   // deletes temp files, stops watchers
    static void PurgeStaleTemp();

    // ---- files
    const std::vector<ShelfItem>& Items() const { return items_; }
    bool Empty() const { return items_.empty(); }
    int IndexOfId(uint32_t id) const;
    int BumpDrops(uint32_t id);   // +1 successful drag-out; returns the new count (0 if the id is gone)
    void SetIconPx(int px);
    void Add(std::vector<std::wstring>&& paths, bool temp = false);
    void RemoveAt(size_t i, bool deleteTempNow);   // false => temp file is deleted later (post-drag)
    void Clear();
    // New base name (no extension). Returns false when the name is unusable or the move failed.
    bool RenameZip(size_t i, const std::wstring& baseName);
    static std::wstring SanitizeName(std::wstring s);
    static std::wstring DefaultZipName();

    // ---- zip
    bool ZipBusy() const { return zipBusy_; }
    bool HasZippable() const;  // at least one staged item that is not itself a zip
    // onlyIds empty = every non-zip item; otherwise exactly those items (the user's selection).
    bool StartZip(const std::wstring& baseName, const std::vector<uint32_t>& onlyIds = {});

    // ---- drag out (blocks inside DoDragDrop). Returns the final DROPEFFECT_*.
    static DWORD DragOut(const std::vector<std::wstring>& paths);

    // ---- screen snip
    bool SnipArmed() const { return snipArmed_; }
    void StartSnip();

    // ---- clipboard ring (newest first)
    const std::vector<std::wstring>& Clips() const { return clips_; }
    void ClearClips() { clips_.clear(); }
    bool CopyClip(size_t i);

    // WM_SHELF_*, WM_CLIPBOARDUPDATE and shelf timers. Returns true when handled.
    bool HandleMessage(UINT m, WPARAM w, LPARAM l);

private:
    void LoadIcon(ShelfItem& it);
    void OnClipboardUpdate();
    void OnZipDone(bool ok, const std::wstring& path);
    void DisarmSnip();
    bool SaveClipboardImageToTemp(std::wstring& outPath);
    void ScheduleDelete(const std::wstring& path);
    void RunCleanup();
    void Changed(bool added) { if (onChanged_) onChanged_(added); }

    HWND notify_ = nullptr;
    std::function<void(bool)> onChanged_;
    std::vector<ShelfItem> items_;
    uint32_t nextId_ = 1;
    int iconPx_ = 32;
    bool zipBusy_ = false;

    bool snipArmed_ = false;
    ULONGLONG snipUntil_ = 0;
    std::wstring pendingSnipPng_;
    std::shared_ptr<SnipWatch> watch_;

    std::vector<std::wstring> clips_;
    DWORD selfClipSeq_ = 0;  // clipboard sequence number of our own CopyClip() write

    std::vector<std::wstring> pendingDelete_;
    int cleanupTries_ = 0;
};

}  // namespace mydock
