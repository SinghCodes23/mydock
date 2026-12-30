#include "core/FileShelf.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <initializer_list>
#include <string_view>

#include "third_party/miniz.h"

namespace fs = std::filesystem;

namespace mydock::linux_app {
namespace {

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string BasenameLower(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    const std::string_view base = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
    return ToLowerAscii(base);
}

std::string StripKnownExt(std::string_view lowerName) {
    if (lowerName.size() > 4 && lowerName.ends_with(".exe")) return std::string(lowerName.substr(0, lowerName.size() - 4));
    if (lowerName.size() > 8 && lowerName.ends_with(".desktop")) return std::string(lowerName.substr(0, lowerName.size() - 8));
    return std::string(lowerName);
}

bool HasExt(const std::string& path, std::initializer_list<const char*> exts) {
    const std::string ext = ToLowerAscii(fs::path(path).extension().string());
    for (const char* e : exts) {
        if (ext == e) return true;
    }
    return false;
}

std::string TimestampNow() {
    const std::time_t t = std::time(nullptr);
    struct tm tmBuf{};
    localtime_r(&t, &tmBuf);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return buf;
}

std::string SanitizeZipBaseName(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c < 32u) continue;
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            continue;
        }
        out.push_back(static_cast<char>(c));
    }
    if (out.size() > 4 && ToLowerAscii(std::string_view(out).substr(out.size() - 4)) == ".zip") {
        out.resize(out.size() - 4);
    }
    if (out.size() > 100) out.resize(100);
    const size_t first = out.find_first_not_of(" .");
    if (first == std::string::npos) return {};
    const size_t last = out.find_last_not_of(" .");
    return out.substr(first, last - first + 1);
}

std::string UniquePath(const std::string& dir, const std::string& base, const std::string& ext) {
    std::error_code ec;
    fs::path p = fs::path(dir) / (base + ext);
    if (!fs::exists(p, ec)) return p.string();
    for (int n = 2; n < 1000; ++n) {
        p = fs::path(dir) / (base + " (" + std::to_string(n) + ")" + ext);
        ec.clear();
        if (!fs::exists(p, ec)) return p.string();
    }
    return (fs::path(dir) / (base + "_" + TimestampNow() + ext)).string();
}

int64_t NowEpochMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

bool AppExcluded(const std::string& sourceApp, const std::vector<std::string>& excludeApps) {
    if (sourceApp.empty() || excludeApps.empty()) return false;
    const std::string srcLower = BasenameLower(sourceApp);
    const std::string srcStem = StripKnownExt(srcLower);
    for (const auto& ex : excludeApps) {
        if (ex.empty()) continue;
        const std::string exLower = BasenameLower(ex);
        const std::string exStem = StripKnownExt(exLower);
        if (srcLower == exLower || (!srcStem.empty() && srcStem == exStem)) return true;
    }
    return false;
}

}  // namespace

FileShelf::~FileShelf() {
    ClearShelf();
}

std::string FileShelf::TempDir() {
    std::string base;
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg) {
        base = std::string(xdg) + "/mydock";
    } else {
        base = "/tmp/mydock-" + std::to_string(static_cast<unsigned long>(::getuid()));
    }
    std::error_code ec;
    fs::create_directories(base, ec);
    (void)::chmod(base.c_str(), 0700);
    return base;
}

void FileShelf::PurgeStaleTemp() {
    const std::string dir = TempDir();
    std::error_code ec;
    const auto now = std::chrono::system_clock::now();
    constexpr auto kMaxAge = std::chrono::hours(24);

    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        std::error_code stEc;
        if (!entry.is_regular_file(stEc) || stEc) continue;
        const std::string fname = entry.path().filename().string();
        if (ToLowerAscii(fname).starts_with("clip_")) {
            fs::remove(entry.path(), stEc);
            continue;
        }
        struct stat st{};
        if (::stat(entry.path().c_str(), &st) != 0) continue;
        const auto mtime = std::chrono::system_clock::from_time_t(st.st_mtime);
        if (now > mtime && (now - mtime) > kMaxAge) {
            fs::remove(entry.path(), stEc);
        }
    }
}

void FileShelf::SetDropLimit(int limit) {
    dropLimit_ = std::max(0, limit);
}

bool FileShelf::AddFile(const std::string& path, bool isTemp) {
    if (path.empty() || items_.size() >= kMaxItems) return false;
    std::error_code ec;
    const fs::file_status st = fs::status(path, ec);
    if (ec || !fs::exists(st)) return false;

    const fs::path fp(path);
    const std::string norm = fp.lexically_normal().string();
    const bool dup = std::any_of(items_.begin(), items_.end(),
                                 [&](const ShelfItem& s) { return s.path == norm || s.path == path; });
    if (dup) return false;

    ShelfItem item;
    item.id = nextItemId_++;
    item.path = norm;
    item.name = fp.filename().string();
    if (item.name.empty()) item.name = norm;
    item.isDir = fs::is_directory(st);
    item.isZip = !item.isDir && HasExt(item.name, {".zip"});
    item.isTemp = isTemp;
    item.dropsLeft = dropLimit_;
    if (!item.isDir && fs::is_regular_file(st)) {
        std::error_code szEc;
        const auto sz = fs::file_size(fp, szEc);
        item.sizeBytes = szEc ? 0 : static_cast<uint64_t>(sz);
    }

    items_.push_back(std::move(item));
    return true;
}

void FileShelf::Remove(uint32_t id) {
    auto it = std::find_if(items_.begin(), items_.end(),
                           [&](const ShelfItem& s) { return s.id == id; });
    if (it == items_.end()) return;
    if (it->isTemp) {
        std::error_code ec;
        fs::remove(it->path, ec);
    }
    selected_.erase(id);
    items_.erase(it);
}

void FileShelf::RemoveSelected() {
    if (selected_.empty()) return;
    std::vector<uint32_t> ids(selected_.begin(), selected_.end());
    for (uint32_t id : ids) Remove(id);
    selected_.clear();
}

void FileShelf::ClearShelf() {
    for (const auto& item : items_) {
        if (item.isTemp) {
            std::error_code ec;
            fs::remove(item.path, ec);
        }
    }
    items_.clear();
    selected_.clear();
}

void FileShelf::ToggleSelect(uint32_t id) {
    const bool exists = std::any_of(items_.begin(), items_.end(),
                                    [&](const ShelfItem& s) { return s.id == id; });
    if (!exists) return;
    if (!selected_.erase(id)) selected_.insert(id);
}

void FileShelf::ClearSelection() {
    selected_.clear();
}

void FileShelf::RecordDropSuccess(const std::vector<uint32_t>& ids) {
    if (dropLimit_ == 0) return;  // 0 = never auto-clean
    std::vector<uint32_t> toRemove;
    for (uint32_t id : ids) {
        auto it = std::find_if(items_.begin(), items_.end(),
                               [&](const ShelfItem& s) { return s.id == id; });
        if (it == items_.end()) continue;
        --it->dropsLeft;
        if (it->dropsLeft <= 0) toRemove.push_back(id);
    }
    for (uint32_t id : toRemove) Remove(id);
}

std::string FileShelf::CreateZip(const std::string& baseName, const std::vector<uint32_t>& ids) {
    std::vector<ShelfItem> inputs;
    for (const auto& item : items_) {
        const bool take = ids.empty()
                              ? !item.isZip
                              : (std::find(ids.begin(), ids.end(), item.id) != ids.end());
        if (take) inputs.push_back(item);
    }
    if (inputs.empty()) return {};

    std::string cleanBase = SanitizeZipBaseName(baseName);
    if (cleanBase.empty()) cleanBase = "Archive_" + TimestampNow();
    const std::string outPath = UniquePath(TempDir(), cleanBase, ".zip");

    mz_zip_archive z{};
    if (!mz_zip_writer_init_file(&z, outPath.c_str(), 0)) return {};

    int added = 0;
    auto addOneFile = [&](const std::string& srcPath, const std::string& archiveName) {
        const bool stored = HasExt(srcPath, {
            ".zip", ".7z", ".rar", ".gz", ".jpg", ".jpeg", ".png", ".webp",
            ".gif", ".mp3", ".m4a", ".aac", ".mp4", ".mkv", ".mov", ".avi",
            ".docx", ".xlsx", ".pptx"
        });
        const mz_uint level = stored ? static_cast<mz_uint>(MZ_NO_COMPRESSION)
                                     : static_cast<mz_uint>(MZ_DEFAULT_LEVEL);
        if (mz_zip_writer_add_file(&z, archiveName.c_str(), srcPath.c_str(), nullptr, 0, level)) {
            ++added;
        }
    };

    std::unordered_set<std::string> usedTop;
    for (const auto& item : inputs) {
        const fs::path fp(item.path);
        std::string stem = item.isDir ? fp.filename().string() : fp.stem().string();
        std::string ext = item.isDir ? std::string() : fp.extension().string();
        std::string top = stem + ext;
        for (int n = 2; usedTop.count(ToLowerAscii(top)); ++n) {
            top = stem + " (" + std::to_string(n) + ")" + ext;
        }
        usedTop.insert(ToLowerAscii(top));

        if (!item.isDir) {
            std::error_code ec;
            if (fs::is_regular_file(fp, ec)) addOneFile(item.path, top);
            continue;
        }

        std::error_code ec;
        fs::recursive_directory_iterator it(fp, fs::directory_options::skip_permission_denied, ec);
        fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code fEc;
            if (!it->is_regular_file(fEc) || fEc) continue;
            const fs::path rel = fs::relative(it->path(), fp, fEc);
            if (fEc) continue;
            addOneFile(it->path().string(), top + "/" + rel.generic_string());
        }
    }

    const bool ok = added > 0 && mz_zip_writer_finalize_archive(&z);
    mz_zip_writer_end(&z);
    if (!ok) {
        std::error_code ec;
        fs::remove(outPath, ec);
        return {};
    }

    AddFile(outPath, true);
    return outPath;
}

bool FileShelf::RenameZip(uint32_t id, const std::string& newBaseName) {
    auto it = std::find_if(items_.begin(), items_.end(),
                           [&](const ShelfItem& s) { return s.id == id; });
    if (it == items_.end() || !it->isZip) return false;

    const std::string clean = SanitizeZipBaseName(newBaseName);
    if (clean.empty()) return false;

    const fs::path oldPath(it->path);
    const std::string dir = oldPath.parent_path().string();
    fs::path target = fs::path(dir) / (clean + ".zip");
    if (target.lexically_normal() == oldPath.lexically_normal()) return true;

    std::error_code ec;
    if (fs::exists(target, ec)) {
        target = UniquePath(dir, clean, ".zip");
    }
    ec.clear();
    fs::rename(oldPath, target, ec);
    if (ec) return false;

    it->path = target.lexically_normal().string();
    it->name = target.filename().string();
    return true;
}

const std::vector<ShelfItem>& FileShelf::Items() const {
    return items_;
}

const std::unordered_set<uint32_t>& FileShelf::Selected() const {
    return selected_;
}

size_t FileShelf::PinnedPrefix() const {
    size_t n = 0;
    while (n < clips_.size() && clips_[n].pinned) ++n;
    return n;
}

void FileShelf::TrimClips() {
    while (clips_.size() > kClipSlots) {
        bool removed = false;
        for (size_t i = clips_.size(); i-- > 0;) {
            if (!clips_[i].pinned) {
                clips_.erase(clips_.begin() + static_cast<std::ptrdiff_t>(i));
                removed = true;
                break;
            }
        }
        if (!removed) break;
    }
}

bool FileShelf::AddClipText(const std::string& text, const std::string& sourceApp,
                            const std::vector<std::string>& excludeApps) {
    if (clipPaused_ || text.empty() || text.size() > kClipMaxChars) return false;
    if (AppExcluded(sourceApp, excludeApps)) return false;

    const int64_t now = NowEpochMs();
    auto existing = std::find_if(clips_.begin(), clips_.end(),
                                 [&](const ClipEntry& e) { return e.text == text; });
    if (existing != clips_.end()) {
        ClipEntry entry = std::move(*existing);
        clips_.erase(existing);
        entry.timestamp = now;
        if (!sourceApp.empty()) entry.sourceApp = sourceApp;
        const size_t pos = entry.pinned ? 0 : PinnedPrefix();
        clips_.insert(clips_.begin() + static_cast<std::ptrdiff_t>(pos), std::move(entry));
        return true;
    }

    ClipEntry entry;
    entry.id = nextClipId_++;
    entry.text = text;
    entry.sourceApp = sourceApp;
    entry.pinned = false;
    entry.timestamp = now;
    clips_.insert(clips_.begin() + static_cast<std::ptrdiff_t>(PinnedPrefix()), std::move(entry));
    TrimClips();
    return true;
}

void FileShelf::TogglePin(uint32_t id) {
    auto it = std::find_if(clips_.begin(), clips_.end(),
                           [&](const ClipEntry& e) { return e.id == id; });
    if (it == clips_.end()) return;

    const size_t origIdx = static_cast<size_t>(it - clips_.begin());
    ClipEntry entry = std::move(*it);
    clips_.erase(it);

    if (!entry.pinned && PinnedPrefix() >= kClipMaxPinned) {
        clips_.insert(clips_.begin() + static_cast<std::ptrdiff_t>(std::min(origIdx, clips_.size())),
                      std::move(entry));
        return;
    }

    entry.pinned = !entry.pinned;
    const size_t pos = entry.pinned ? 0 : PinnedPrefix();
    clips_.insert(clips_.begin() + static_cast<std::ptrdiff_t>(pos), std::move(entry));
}

void FileShelf::DeleteClip(uint32_t id) {
    auto it = std::find_if(clips_.begin(), clips_.end(),
                           [&](const ClipEntry& e) { return e.id == id; });
    if (it != clips_.end()) clips_.erase(it);
}

void FileShelf::ClearClips() {
    for (size_t i = clips_.size(); i-- > 0;) {
        if (!clips_[i].pinned) {
            clips_.erase(clips_.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

void FileShelf::SetClipPaused(bool paused) {
    clipPaused_ = paused;
}

bool FileShelf::ClipPaused() const {
    return clipPaused_;
}

const std::vector<ClipEntry>& FileShelf::Clips() const {
    return clips_;
}

}  // namespace mydock::linux_app
