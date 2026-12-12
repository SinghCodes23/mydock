#pragma once
// Searches the user's files through the Windows Search index (the same one File Explorer uses), off the UI thread.
// A query is debounced (a pause in typing), so it only runs for what you actually settled on.
#include <windows.h>

#include "FileIndex.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mydock {

class FileSearch {
public:
    ~FileSearch() { Stop(); }
    void Start(HWND hwnd, UINT msg);
    void Stop();
    void Query(const std::wstring& q, bool content = false);  // content: look inside files (c: query), names are ignored. // newest query wins; the answer arrives as the posted message
    void Cancel();                      // drop whatever is pending
    void SetFolders(std::vector<std::wstring> f) { index_.SetFolders(std::move(f)); }  // the folders the user chose
    void Touch() { index_.Touch(); }    // the launcher opened: load / refresh the name index
    // The latest answer and the text it was for.
    size_t IndexCount() const { return index_.Count(); }  // names in the index (for the timing readout)
    bool Take(std::wstring& forQuery, std::vector<FileHit>& out);

private:
    void Run();
    FileIndex index_;
    HWND hwnd_ = nullptr;
    UINT msg_ = 0;
    std::thread th_;
    std::mutex mtx_;
    std::condition_variable cv_;
    bool quit_ = false, pending_ = false;
    std::wstring pendingQ_;
    bool pendingContent_ = false;
    ULONGLONG pendingAt_ = 0;
    std::wstring doneQ_;
    std::vector<FileHit> done_;
    bool haveDone_ = false;
};

}  // namespace mydock
