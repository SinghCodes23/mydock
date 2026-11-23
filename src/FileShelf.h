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
inline constexpr UINT WM_SHELF_CLIPIMG = WM_APP + 13;   // lParam = new ClipImageResult (a copied image, encoded off-thread)
// Timer ids owned by the shelf (the window forwards WM_TIMER with these ids).
inline constexpr UINT_PTR IDT_SHELF_SNIP = 101;
inline constexpr UINT_PTR IDT_SHELF_CLEANUP = 102;
inline constexpr UINT_PTR IDT_SHELF_SNIPPOLL = 103;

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

// One clipboard history entry: text, or an image kept as a full-size PNG on disk (only a small thumbnail lives in RAM).
struct ClipEntry {
    uint32_t id = 0;
    bool image = false;
    bool pinned = false;
    std::wstring text;           // text entries
    std::wstring png;            // image entries: full pixel size PNG in %TEMP%\mydock
    int w = 0, h = 0;            // image size in pixels
    uint64_t bytes = 0;          // PNG size on disk
    uint64_t hash = 0;           // quick content hash (skips copying the same image twice)
    std::wstring src;            // lower-case exe name of the app that copied it ("" = unknown)
    int tw = 0, th = 0;          // thumbnail size
    std::vector<uint32_t> thumb; // tw*th premultiplied BGRA
};

struct ClipImageResult {  // worker -> window
    bool ok = false;
    std::wstring png;
    int w = 0, h = 0;
    uint64_t bytes = 0, hash = 0;
    int tw = 0, th = 0;
    std::vector<uint32_t> thumb;
    std::wstring src;
};

// The File Dock model: staged *paths* (never contents), their cached icons, zip creation,
// drag-out, screen-snip staging and the 5-slot clipboard ring. No UI in here.
class FileShelf {
public:
    static constexpr size_t kMaxItems = 256;
    static constexpr size_t kClipSlots = 20;
    static constexpr size_t kClipMaxPinned = 10;
    static constexpr size_t kClipMaxChars = 20000;           // longer text is not recorded (never cut in half)
    static constexpr uint64_t kClipImageBudget = 100ull << 20;  // PNG bytes kept on disk (pinned ones excepted)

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
    void CancelSnip() { DisarmSnip(); Changed(false); }

    // ---- clipboard history (pinned first, then newest first)
    const std::vector<ClipEntry>& Clips() const { return clips_; }
    uint32_t ClipEvents() const { return clipEvents_; }
    void ClearClips();                 // everything except pinned entries
    bool CopyClip(size_t i);           // puts the entry back on the clipboard (text, or image as DIB + PNG)
    bool TogglePin(size_t i);          // false when the pin limit is reached
    void RemoveClip(size_t i) { RemoveClipAt(i); }
    void RemoveClipsFrom(const std::wstring& lowerExe);   // forget everything one app copied
    int IndexOfClipId(uint32_t id) const;
    bool ClipToShelf(size_t i);        // an image entry becomes a file on the shelf
    bool SetClipboardText(const std::wstring& text);      // e.g. "Copy path"; not recorded in the history
    void AddExclude(const std::wstring& lowerExe) { if (!lowerExe.empty()) exclude_.push_back(lowerExe); }
    bool Paused() const { return paused_; }
    void SetPaused(bool p) { paused_ = p; }
    void SetExcludeExes(std::vector<std::wstring> lowerNames) { exclude_ = std::move(lowerNames); }

    // WM_SHELF_*, WM_CLIPBOARDUPDATE and shelf timers. Returns true when handled.
    bool HandleMessage(UINT m, WPARAM w, LPARAM l);

private:
    void LoadIcon(ShelfItem& it);
    void OnClipboardUpdate();
    std::wstring SourceExe() const;  // exe name of the clipboard owner, lower case
    bool SourceExcluded() const;
    void AddClipText(std::wstring&& text, std::wstring&& src);
    void StartClipImage(std::vector<BYTE>&& dib, std::wstring&& src);
    void OnClipImage(std::unique_ptr<ClipImageResult> r);
    void TrimClips();
    void RemoveClipAt(size_t i);
    size_t PinnedPrefix() const;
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
    ULONGLONG snipStart_ = 0;
    ULONGLONG snipGoneAt_ = 0;
    bool snipSeen_ = false;
    HWND snipFg0_ = nullptr;      // foreground window before the capture started
    bool snipFgMoved_ = false;    // the capture UI took the foreground
    std::wstring pendingSnipPng_;
    std::shared_ptr<SnipWatch> watch_;

    std::vector<ClipEntry> clips_;
    uint32_t nextClipId_ = 1;
    uint32_t clipEvents_ = 0;  // bumped whenever something is copied into the history (drives the copy toast)
    uint32_t clipSeq_ = 0;
    int imgJobs_ = 0;
    bool paused_ = false;
    std::vector<std::wstring> exclude_;
    DWORD selfClipSeq_ = 0;  // clipboard sequence number of our own CopyClip() write

    std::vector<std::wstring> pendingDelete_;
    int cleanupTries_ = 0;
};

}  // namespace mydock
