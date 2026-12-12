#include "FileIndex.h"

#include <shlobj.h>

#include <algorithm>
#include <cwctype>
#include <queue>
#include <string_view>

namespace mydock {
namespace {

constexpr ULONGLONG kIdleUnloadMs = 10ull * 60ull * 1000ull;
constexpr size_t kMaxRecs = 2'500'000;

bool Skip(const wchar_t* n) {
    static const wchar_t* k[] = {L"node_modules", L".git", L".svn", L".hg", L"__pycache__", L"$recycle.bin", L"system volume information", L"appdata", L".cache", L".gradle"};
    std::wstring l = n;
    for (auto& c : l) c = (wchar_t)towlower(c);
    for (const wchar_t* s : k) if (l == s) return true;
    return false;
}

// Documents and pictures first; programs, libraries and temp files last.
int ExtBonus(std::wstring_view lname) {
    const size_t dot = lname.rfind(L'.');
    if (dot == std::wstring_view::npos) return 0;
    const std::wstring_view e = lname.substr(dot + 1);
    for (const wchar_t* d : {L"pdf", L"docx", L"doc", L"pptx", L"xlsx", L"txt", L"md", L"epub", L"png", L"jpg", L"jpeg", L"mp4", L"mkv", L"mp3", L"zip", L"csv"})
        if (e == d) return 60;
    for (const wchar_t* d : {L"dll", L"sys", L"tmp", L"log", L"dat", L"cache", L"pyc", L"obj", L"pdb", L"lib"})
        if (e == d) return -120;
    return 0;
}

int Score(std::wstring_view name, std::wstring_view q) {
    if (name == q) return 1000;
    if (name.compare(0, q.size(), q) == 0) return 900 - (int)std::min<size_t>(name.size() - q.size(), 100);
    size_t pos = 0;
    while ((pos = name.find(L' ', pos)) != std::wstring_view::npos) {
        ++pos;
        if (name.compare(pos, q.size(), q) == 0) return 720 - (int)std::min<size_t>(pos, 100);
    }
    const size_t sub = name.find(q);
    return sub != std::wstring_view::npos ? 520 - (int)std::min<size_t>(sub, 100) : 0;
}

}  // namespace

void FileIndex::SetFolders(std::vector<std::wstring> folders) {
    {
        std::lock_guard<std::mutex> g(mtx_);
        if (folders == folders_) return;
        folders_ = std::move(folders);
    }
    if (running_) {  // rebuild with the new folders
        restart_ = true;
        if (stop_) SetEvent(stop_);
    }
}

void FileIndex::Touch() {
    lastUse_ = GetTickCount64();
    if (running_) return;
    if (th_.joinable()) th_.join();  // a finished (idle-unloaded) worker
    if (!stop_) stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ResetEvent(stop_);
    running_ = true;
    th_ = std::thread([this] { Run(); });
}

void FileIndex::Stop() {
    if (th_.joinable()) {
        if (stop_) SetEvent(stop_);
        restart_ = false;
        th_.join();
    }
    if (stop_) { CloseHandle(stop_); stop_ = nullptr; }
}

void FileIndex::Clear() {
    std::lock_guard<std::mutex> g(mtx_);
    ready_ = false;
    std::vector<std::wstring>().swap(dirs_);
    std::unordered_map<std::wstring, uint32_t>().swap(dirMap_);
    std::vector<Rec>().swap(recs_);
    std::wstring().swap(blob_);
}

uint32_t FileIndex::InternDir(const std::wstring& path) {  // mtx_ held
    auto it = dirMap_.find(path);
    if (it != dirMap_.end()) return it->second;
    const uint32_t id = (uint32_t)dirs_.size();
    dirs_.push_back(path);
    dirMap_.emplace(path, id);
    return id;
}

void FileIndex::AddEntry(uint32_t dir, const wchar_t* name, size_t len, bool isDir) {  // mtx_ held
    if (recs_.size() >= kMaxRecs || len == 0 || len > 0xFFFF) return;
    recs_.push_back({(uint32_t)blob_.size(), dir, (uint16_t)len, (uint8_t)isDir});
    blob_.append(name, len);
}

// Walks one folder tree; takes the lock only to hand over each folder's batch, so searches stay responsive.
void FileIndex::Crawl(uint32_t rootDir) {
    std::vector<uint32_t> stack{rootDir};
    while (!stack.empty()) {
        if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return;
        const uint32_t d = stack.back();
        stack.pop_back();
        std::wstring path;
        {
            std::lock_guard<std::mutex> g(mtx_);
            path = dirs_[d];
        }
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW((path + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        struct Item { std::wstring name; bool dir; };
        std::vector<Item> batch;
        do {
            const wchar_t* n = fd.cFileName;
            if (n[0] == L'.' && (!n[1] || (n[1] == L'.' && !n[2]))) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) continue;
            const bool dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (dir && ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || Skip(n))) continue;  // junctions loop; build folders are noise
            batch.push_back({n, dir});
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        std::lock_guard<std::mutex> g(mtx_);
        for (const Item& it : batch) {
            AddEntry(d, it.name.data(), it.name.size(), it.dir);
            if (it.dir) stack.push_back(InternDir(path + L"\\" + it.name));
        }
    }
}

// Keeps the index current: a created or renamed file is added at once (removed ones are dropped when a search finds them gone).
void FileIndex::Watch(const std::vector<std::wstring>& roots) {
    struct W { HANDLE dir, ev; OVERLAPPED ov; std::vector<BYTE> buf; std::wstring root; };
    std::vector<W*> ws;
    auto arm = [](W* w) {
        ResetEvent(w->ev);
        ZeroMemory(&w->ov, sizeof(w->ov));
        w->ov.hEvent = w->ev;
        return ReadDirectoryChangesW(w->dir, w->buf.data(), (DWORD)w->buf.size(), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME, nullptr, &w->ov, nullptr) != 0;
    };
    for (const auto& r : roots) {
        HANDLE d = CreateFileW(r.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (d == INVALID_HANDLE_VALUE) continue;
        auto* w = new W{d, CreateEventW(nullptr, TRUE, FALSE, nullptr), {}, std::vector<BYTE>(64 * 1024), r};
        if (!arm(w)) { CloseHandle(d); CloseHandle(w->ev); delete w; continue; }
        ws.push_back(w);
    }
    std::vector<HANDLE> hs{stop_};
    for (W* w : ws) hs.push_back(w->ev);
    while (!ws.empty()) {
        const DWORD r = WaitForMultipleObjects((DWORD)hs.size(), hs.data(), FALSE, 60000);
        if (r == WAIT_OBJECT_0) break;
        if (r == WAIT_TIMEOUT) {
            if (GetTickCount64() - lastUse_ > kIdleUnloadMs) break;  // unused for a while: give the memory back
            continue;
        }
        if (r < WAIT_OBJECT_0 || r >= WAIT_OBJECT_0 + hs.size()) break;
        W* w = ws[r - WAIT_OBJECT_0 - 1];
        DWORD got = 0;
        if (!GetOverlappedResult(w->dir, &w->ov, &got, FALSE)) break;
        if (got == 0) { restart_ = true; break; }  // the buffer overflowed: easiest is a fresh crawl
        std::vector<std::pair<std::wstring, bool>> added;  // full path, is dir
        for (BYTE* p = w->buf.data();;) {
            auto* fi = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(p);
            if (fi->Action == FILE_ACTION_ADDED || fi->Action == FILE_ACTION_RENAMED_NEW_NAME) {
                const std::wstring full = w->root + L"\\" + std::wstring(fi->FileName, fi->FileNameLength / sizeof(wchar_t));
                const DWORD a = GetFileAttributesW(full.c_str());
                if (a != INVALID_FILE_ATTRIBUTES) added.emplace_back(full, (a & FILE_ATTRIBUTE_DIRECTORY) != 0);
            }
            if (!fi->NextEntryOffset) break;
            p += fi->NextEntryOffset;
        }
        for (const auto& [full, isDir] : added) {
            const size_t cut = full.find_last_of(L'\\');
            if (cut == std::wstring::npos) continue;
            const std::wstring parent = full.substr(0, cut), name = full.substr(cut + 1);
            if (Skip(name.c_str())) continue;
            uint32_t sub = 0;
            {
                std::lock_guard<std::mutex> g(mtx_);
                AddEntry(InternDir(parent), name.data(), name.size(), isDir);
                if (isDir) sub = InternDir(full);
            }
            if (isDir) Crawl(sub);  // a folder moved in brings its contents
        }
        arm(w);
    }
    for (W* w : ws) {
        CancelIoEx(w->dir, nullptr);
        CloseHandle(w->dir);
        CloseHandle(w->ev);
        delete w;
    }
}

// ---- the name list saved between runs (%LOCALAPPDATA%\mydock\names.bin: file and folder names only), so the first search
// after starting is instant. Valid for 6 hours and only for the same folder list; mydock's watcher keeps it fresh while running.
namespace {
constexpr uint32_t kCacheMagic = 0x3149444d;  // "MDI1"
constexpr ULONGLONG kCacheMaxAge = 6ull * 3600ull * 10000000ull;  // FILETIME ticks

std::wstring CachePath(bool makeDir) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        out = std::wstring(p) + L"\\mydock";
        CoTaskMemFree(p);
        if (makeDir) CreateDirectoryW(out.c_str(), nullptr);
        out += L"\\names.bin";
    }
    return out;
}

ULONGLONG NowTicks() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

bool WriteAll(HANDLE h, const void* d, size_t n) {
    DWORD w = 0;
    return WriteFile(h, d, (DWORD)n, &w, nullptr) && w == n;
}
bool ReadAll(HANDLE h, void* d, size_t n) {
    DWORD r = 0;
    return ReadFile(h, d, (DWORD)n, &r, nullptr) && r == n;
}
}  // namespace

void FileIndex::SaveCache(const std::vector<std::wstring>&) {}  // nothing is saved: the name list is rebuilt in memory at every start

bool FileIndex::LoadCache(const std::vector<std::wstring>&) {
    const std::wstring path = CachePath(false);  // delete a list an older version left behind
    if (!path.empty()) DeleteFileW(path.c_str());
    return false;
}

void FileIndex::Run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        restart_ = false;
        ResetEvent(stop_);
        std::vector<std::wstring> roots;
        {
            std::lock_guard<std::mutex> g(mtx_);
            roots = folders_;
        }
        Clear();
        const bool fromCache = LoadCache(roots);
        if (!fromCache) {
            for (const auto& r : roots) {
                if (GetFileAttributesW(r.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
                uint32_t id;
                {
                    std::lock_guard<std::mutex> g(mtx_);
                    id = InternDir(r);
                }
                Crawl(id);
                if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) break;
            }
        }
        if (WaitForSingleObject(stop_, 0) != WAIT_OBJECT_0) {
            ready_ = true;
            if (!fromCache) SaveCache(roots);  // the first crawl is saved at once, so a crash does not lose it
            Watch(roots);
            if (!restart_ && ready_) SaveCache(roots);  // with everything the watcher saw since
        }
        if (restart_) continue;
        break;
    }
    Clear();
    running_ = false;
}

void FileIndex::Search(const std::wstring& q, size_t maxHits, std::vector<FileHit>& out) {
    out.clear();
    if (!ready_ || q.size() < 2) return;
    std::vector<std::wstring> toks;
    {
        std::wstring cur;
        for (wchar_t c : q) {
            if (iswspace(c)) { if (!cur.empty()) toks.push_back(std::move(cur)); cur.clear(); }
            else cur.push_back((wchar_t)towlower(c));
        }
        if (!cur.empty()) toks.push_back(std::move(cur));
    }
    if (toks.empty()) return;
    std::wstring lq;
    for (size_t i = 0; i < toks.size(); ++i) { if (i) lq += L' '; lq += toks[i]; }
    using Cand = std::pair<int, uint32_t>;
    auto cmp = [](const Cand& a, const Cand& b) { return a.first > b.first; };
    std::priority_queue<Cand, std::vector<Cand>, decltype(cmp)> best(cmp);
    const size_t keep = maxHits * 3;  // some will turn out to be gone
    struct CandInfo { std::wstring name, dir; bool isDir; };
    std::vector<CandInfo> cands;
    {
        std::lock_guard<std::mutex> g(mtx_);
        std::wstring low;
        for (uint32_t i = 0; i < (uint32_t)recs_.size(); ++i) {
            const Rec& r = recs_[i];
            low.assign(blob_, r.off, r.len);
            for (auto& c : low) c = (wchar_t)towlower(c);
            bool all = true;
            for (const auto& t : toks) if (low.find(t) == std::wstring::npos) { all = false; break; }
            if (!all) continue;
            int s = toks.size() == 1 ? Score(low, lq) : 480 + Score(low, toks[0]) / 10;
            if (!s) continue;
            s += ExtBonus(low) - (r.isDir ? 25 : 0);
            if (best.size() < keep) best.push({s, i});
            else if (s > best.top().first) { best.pop(); best.push({s, i}); }
        }
        std::vector<Cand> top;
        while (!best.empty()) { top.push_back(best.top()); best.pop(); }
        std::reverse(top.begin(), top.end());  // best first
        for (const Cand& c : top) {
            const Rec& r = recs_[c.second];
            cands.push_back({blob_.substr(r.off, r.len), dirs_[r.dir], r.isDir != 0});
        }
    }
    for (auto& c : cands) {  // drop what no longer exists (deleted or renamed since it was indexed)
        const std::wstring path = c.dir + L"\\" + c.name;
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        FileHit h;
        h.name = c.name;
        h.path = path;
        h.isDir = c.isDir;
        out.push_back(std::move(h));
        if (out.size() >= maxHits) break;
    }
}

}  // namespace mydock
