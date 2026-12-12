#include "FileSearch.h"

#include <shlobj.h>

#include <algorithm>
#include <chrono>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Search.h>
#include <winrt/Windows.Storage.h>

namespace mydock {

using namespace winrt;
using namespace Windows::Storage;
using namespace Windows::Storage::Search;

void FileSearch::Start(HWND hwnd, UINT msg) {
    if (th_.joinable()) return;
    hwnd_ = hwnd;
    msg_ = msg;
    quit_ = false;
    index_.Touch();
    th_ = std::thread([this] { Run(); });
}

void FileSearch::Stop() {
    index_.Stop();
    if (!th_.joinable()) return;
    {
        std::lock_guard<std::mutex> g(mtx_);
        quit_ = true;
    }
    cv_.notify_all();
    th_.join();
}

void FileSearch::Query(const std::wstring& q, bool content) {
    {
        std::lock_guard<std::mutex> g(mtx_);
        pendingQ_ = q;
        pendingContent_ = content;
        pendingAt_ = GetTickCount64();
        pending_ = true;
    }
    cv_.notify_all();
}

void FileSearch::Cancel() {
    std::lock_guard<std::mutex> g(mtx_);
    pending_ = false;
}

bool FileSearch::Take(std::wstring& forQuery, std::vector<FileHit>& out) {
    std::lock_guard<std::mutex> g(mtx_);
    if (!haveDone_) return false;
    forQuery = doneQ_;
    out = done_;
    return true;
}

void FileSearch::Run() {
    try {
        init_apartment(apartment_type::multi_threaded);
    } catch (...) {
        return;
    }
    StorageFolder folder{nullptr};
    for (;;) {
        std::wstring q;
        bool content = false;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [this] { return quit_ || pending_; });
            if (quit_) return;
            // debounce: wait until typing paused for 160 ms
            const ULONGLONG ready = pendingAt_ + 110;
            const ULONGLONG now = GetTickCount64();
            if (now < ready) {
                cv_.wait_for(lk, std::chrono::milliseconds(ready - now));
                continue;  // re-check: a newer keystroke moves the deadline
            }
            q = pendingQ_;
            content = pendingContent_;
            pending_ = false;
        }
        std::vector<FileHit> hits;
        if (!content) index_.Search(q, 16, hits);  // filename matches from mydock's own index come first
        try {
            if (!folder) {
                PWSTR prof = nullptr;
                if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &prof)) && prof) {
                    folder = StorageFolder::GetFolderFromPathAsync(prof).get();
                    CoTaskMemFree(prof);
                }
            }
            if (folder) {
                QueryOptions qo;
                std::wstring aqs = q;
                if (content) {  // inside the files: strip quotes, ask the indexer for System.Search.Contents
                    aqs.erase(std::remove(aqs.begin(), aqs.end(), L'"'), aqs.end());
                    aqs = L"System.Search.Contents:\"" + aqs + L"\"";
                }
                qo.UserSearchFilter(hstring(aqs));
                qo.FolderDepth(FolderDepth::Deep);
                qo.IndexerOption(IndexerOption::OnlyUseIndexer);
                auto files = folder.CreateFileQueryWithOptions(qo).GetFilesAsync(0, content ? 30 : 12).get();
                for (auto const& f : files) {
                    FileHit h;
                    h.name = f.Name().c_str();
                    h.path = f.Path().c_str();
                    h.isDir = false;
                    if (h.path.empty()) continue;
                    bool dup = false;  // the same file may already be there from the name index
                    for (const FileHit& o : hits) if (_wcsicmp(o.path.c_str(), h.path.c_str()) == 0) { dup = true; break; }
                    if (!dup) hits.push_back(std::move(h));
                }
            }
        } catch (...) {
        }
        {
            std::lock_guard<std::mutex> g(mtx_);
            if (pending_) continue;  // typed on meanwhile: this answer is already stale
            doneQ_ = content ? L"\x01" + q : q;
            done_ = std::move(hits);
            haveDone_ = true;
        }
        if (hwnd_) PostMessageW(hwnd_, msg_, 0, 0);
    }
}

}  // namespace mydock
