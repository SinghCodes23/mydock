#pragma once
// mydock's own file-name index over the folders the user chose: a background crawl of just names, kept fresh with
// ReadDirectoryChangesW (a file you download is findable within a second), and dropped from memory after 10 idle minutes.
#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace mydock {

struct FileHit {
    std::wstring name, path;  // path = full path of the file
    bool isDir = false;
};

class FileIndex {
public:
    ~FileIndex() { Stop(); }
    void SetFolders(std::vector<std::wstring> folders);  // changes restart the crawl (if it is running)
    void Touch();                                        // the launcher opened: load / refresh the idle clock
    void Stop();
    bool Ready() const { return ready_; }
    size_t Count() const { std::lock_guard<std::mutex> g(mtx_); return recs_.size(); }
    // Best name matches first, folders last among equals. Empty until the first crawl has finished.
    void Search(const std::wstring& q, size_t maxHits, std::vector<FileHit>& out);

private:
    struct Rec { uint32_t off, dir; uint16_t len; uint8_t isDir; };
    void Run();
    void Crawl(uint32_t rootDir);
    void AddEntry(uint32_t dir, const wchar_t* name, size_t len, bool isDir);
    uint32_t InternDir(const std::wstring& path);
    void Watch(const std::vector<std::wstring>& roots);
    void Clear();
    bool LoadCache(const std::vector<std::wstring>& roots);  // the saved name list, when it is for these folders and recent
    void SaveCache(const std::vector<std::wstring>& roots);

    mutable std::mutex mtx_;
    std::vector<std::wstring> folders_;
    std::vector<std::wstring> dirs_;
    std::unordered_map<std::wstring, uint32_t> dirMap_;
    std::vector<Rec> recs_;
    std::wstring blob_;
    std::thread th_;
    HANDLE stop_ = nullptr;
    std::atomic<bool> ready_{false}, running_{false}, restart_{false};
    std::atomic<ULONGLONG> lastUse_{0};
};

}  // namespace mydock
