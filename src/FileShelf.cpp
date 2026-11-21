#include "FileShelf.h"

#include <knownfolders.h>
#include <process.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <unordered_set>

#include "Util.h"
#include "third_party/miniz.h"

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace mydock {
namespace {

std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

bool EqNoCase(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

std::wstring TempDir() {
    wchar_t buf[MAX_PATH + 2];
    DWORD n = GetTempPathW((DWORD)std::size(buf), buf);
    std::wstring d(buf, n);
    if (!d.empty() && d.back() != L'\\') d += L'\\';
    d += L"mydock\\";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring UniquePath(const std::wstring& dir, const std::wstring& base, const std::wstring& ext) {
    std::wstring p = dir + base + ext;
    for (int n = 2; Exists(p) && n < 1000; ++n) p = dir + base + L" (" + std::to_wstring(n) + L")" + ext;
    return p;
}

std::wstring Timestamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t b[32];
    swprintf_s(b, L"%04d%02d%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return b;
}

bool HasExt(const std::wstring& path, std::initializer_list<const wchar_t*> exts) {
    const wchar_t* e = PathFindExtensionW(path.c_str());
    for (auto* x : exts)
        if (_wcsicmp(e, x) == 0) return true;
    return false;
}

// -------------------------------------------------------------------- zip worker
struct ZipJob {
    std::vector<std::wstring> inputs;
    std::wstring out;
    HWND hwnd;
};

bool ZipFiles(const ZipJob& job) {
    mz_zip_archive z{};
    const std::string outU = ToUtf8(job.out);
    if (!mz_zip_writer_init_file(&z, outU.c_str(), 0)) return false;

    int added = 0;
    auto addFile = [&](const std::wstring& src, const std::wstring& entry) {
        // Already-compressed formats are stored: faster and no size gain from deflating them.
        const mz_uint level = HasExt(src, {L".zip", L".7z", L".rar", L".gz", L".jpg", L".jpeg", L".png", L".webp",
                                           L".gif", L".mp3", L".m4a", L".aac", L".mp4", L".mkv", L".mov", L".avi",
                                           L".docx", L".xlsx", L".pptx"})
                                  ? (mz_uint)MZ_NO_COMPRESSION
                                  : (mz_uint)MZ_DEFAULT_LEVEL;
        if (mz_zip_writer_add_file(&z, ToUtf8(entry).c_str(), ToUtf8(src).c_str(), nullptr, 0, level)) ++added;
    };

    std::unordered_set<std::wstring> usedTop;  // lower-cased top-level names, to avoid collisions
    for (const std::wstring& p : job.inputs) {
        const fs::path fp(p);
        std::wstring stem = fp.stem().wstring(), ext = fp.extension().wstring();
        const bool isDir = (GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (isDir) { stem = fp.filename().wstring(); ext.clear(); }
        std::wstring top = stem + ext;
        for (int n = 2; usedTop.count(ToLower(top)); ++n) top = stem + L" (" + std::to_wstring(n) + L")" + ext;
        usedTop.insert(ToLower(top));

        if (!isDir) {
            if (Exists(p)) addFile(p, top);
            continue;
        }
        std::error_code ec;
        fs::recursive_directory_iterator it(fp, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code ec2;
            if (!it->is_regular_file(ec2)) continue;
            const fs::path rel = fs::relative(it->path(), fp, ec2);
            if (ec2) continue;
            addFile(it->path().wstring(), top + L"/" + rel.generic_wstring());
        }
    }

    bool ok = added > 0 && mz_zip_writer_finalize_archive(&z);
    mz_zip_writer_end(&z);
    if (!ok) DeleteFileW(job.out.c_str());
    return ok;
}

unsigned __stdcall ZipThread(void* p) {
    std::unique_ptr<ZipJob> job(static_cast<ZipJob*>(p));
    const bool ok = ZipFiles(*job);
    PostMessageW(job->hwnd, WM_SHELF_ZIPDONE, ok ? 1 : 0, (LPARAM) new std::wstring(ok ? job->out : std::wstring()));
    return 0;
}

// -------------------------------------------------------------------- drag source
class DropSource final : public IDropSource {
public:
    STDMETHODIMP QueryInterface(REFIID r, void** v) override {
        if (r == IID_IUnknown || r == IID_IDropSource) { *v = static_cast<IDropSource*>(this); AddRef(); return S_OK; }
        *v = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&ref_);
        if (!r) delete this;
        return r;
    }
    STDMETHODIMP QueryContinueDrag(BOOL esc, DWORD keys) override {
        if (esc) return DRAGDROP_S_CANCEL;
        if (!(keys & MK_LBUTTON)) return DRAGDROP_S_DROP;
        return S_OK;
    }
    STDMETHODIMP GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
    LONG ref_ = 1;
};

// -------------------------------------------------------------------- snip watcher
std::wstring ScreenshotsDir() {
    PWSTR p = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Screenshots, 0, nullptr, &p))) d = p;
    CoTaskMemFree(p);
    if (d.empty()) {
        p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &p))) d = std::wstring(p) + L"\\Screenshots";
        CoTaskMemFree(p);
    }
    return d;
}

std::vector<std::wstring> ListImages(const std::wstring& dir) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            HasExt(fd.cFileName, {L".png", L".jpg", L".jpeg", L".bmp", L".gif"}))
            out.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

}  // namespace

struct FileShelf::SnipWatch {
    HANDLE cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HWND hwnd = nullptr;
    std::wstring dir;
    std::vector<std::wstring> before;
    ~SnipWatch() { if (cancel) CloseHandle(cancel); }
};

namespace {
// Lives for at most 90 s after the Snip button is pressed, then exits.
unsigned __stdcall SnipThread(void* p) {
    std::unique_ptr<std::shared_ptr<FileShelf::SnipWatch>> holder(static_cast<std::shared_ptr<FileShelf::SnipWatch>*>(p));
    FileShelf::SnipWatch& w = **holder;
    HANDLE h = FindFirstChangeNotificationW(w.dir.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (h == INVALID_HANDLE_VALUE) return 0;  // the clipboard fallback still works
    const ULONGLONG end = GetTickCount64() + 90000;
    HANDLE waits[2] = {w.cancel, h};
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (now >= end) break;
        const DWORD r = WaitForMultipleObjects(2, waits, FALSE, (DWORD)(end - now));
        if (r != WAIT_OBJECT_0 + 1) break;  // cancelled or timed out
        for (const auto& name : ListImages(w.dir)) {
            if (std::find(w.before.begin(), w.before.end(), name) != w.before.end()) continue;
            const std::wstring full = w.dir + L"\\" + name;
            // wait until the file stops growing
            LONGLONG last = -1;
            for (int i = 0; i < 25; ++i) {
                WIN32_FILE_ATTRIBUTE_DATA d{};
                GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &d);
                LONGLONG sz = ((LONGLONG)d.nFileSizeHigh << 32) | d.nFileSizeLow;
                if (sz > 0 && sz == last) break;
                last = sz;
                if (WaitForSingleObject(w.cancel, 100) == WAIT_OBJECT_0) { FindCloseChangeNotification(h); return 0; }
            }
            PostMessageW(w.hwnd, WM_SHELF_SNIPFILE, 0, (LPARAM) new std::wstring(full));
            FindCloseChangeNotification(h);
            return 0;
        }
        if (!FindNextChangeNotification(h)) break;
    }
    FindCloseChangeNotification(h);
    return 0;
}
}  // namespace

// ==================================================================== ShelfItem
bool ShelfItem::IsZip() const { return temp && HasExt(path, {L".zip"}); }
std::wstring ShelfItem::Name() const { return PathFindFileNameW(path.c_str()); }

// ==================================================================== FileShelf
FileShelf::~FileShelf() { Shutdown(); }

void FileShelf::Init(HWND notify, std::function<void(bool)> onChanged) {
    notify_ = notify;
    onChanged_ = std::move(onChanged);
    AddClipboardFormatListener(notify_);  // event-driven: no polling of the clipboard
}

void FileShelf::Shutdown() {
    if (!notify_) return;
    DisarmSnip();
    RemoveClipboardFormatListener(notify_);
    KillTimer(notify_, IDT_SHELF_CLEANUP);
    for (auto& it : items_)
        if (it.temp) DeleteFileW(it.path.c_str());
    for (auto& p : pendingDelete_) DeleteFileW(p.c_str());
    items_.clear();
    pendingDelete_.clear();
    notify_ = nullptr;
}

void FileShelf::PurgeStaleTemp() {
    const std::wstring dir = TempDir();
    FILETIME nowFt;
    GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER now{{nowFt.dwLowDateTime, nowFt.dwHighDateTime}};
    const ULONGLONG day = 24ull * 3600ull * 10000000ull;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        ULARGE_INTEGER t{{fd.ftLastWriteTime.dwLowDateTime, fd.ftLastWriteTime.dwHighDateTime}};
        if (now.QuadPart > t.QuadPart && now.QuadPart - t.QuadPart > day) DeleteFileW((dir + fd.cFileName).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// ---------------------------------------------------------------- files
int FileShelf::IndexOfId(uint32_t id) const {
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].id == id) return (int)i;
    return -1;
}

int FileShelf::BumpDrops(uint32_t id) {
    const int i = IndexOfId(id);
    return i < 0 ? 0 : ++items_[(size_t)i].drops;
}

void FileShelf::SetIconPx(int px) {
    px = std::clamp(px, 16, 128);
    if (px == iconPx_) return;
    iconPx_ = px;
    for (auto& it : items_) LoadIcon(it);
}

void FileShelf::LoadIcon(ShelfItem& it) {
    const int px = iconPx_;
    it.iconPx = px;
    it.icon.assign((size_t)px * px, 0);

    SHFILEINFOW sfi{};
    if (!SHGetFileInfoW(it.path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) || !sfi.hIcon) return;
    ComPtr<IWICImagingFactory> f;
    ComPtr<IWICBitmap> bmp;
    const bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
                    SUCCEEDED(f->CreateBitmapFromHICON(sfi.hIcon, &bmp));
    DestroyIcon(sfi.hIcon);  // the pixels are copied below; never keep GDI handles around
    if (!ok) return;

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(bmp.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom)))
        return;
    UINT w = 0, h = 0;
    conv->GetSize(&w, &h);
    BYTE* dst = reinterpret_cast<BYTE*>(it.icon.data());
    const UINT bytes = (UINT)(it.icon.size() * 4);
    if ((int)w == px && (int)h == px) {
        conv->CopyPixels(nullptr, px * 4, bytes, dst);
    } else {
        ComPtr<IWICBitmapScaler> sc;
        if (SUCCEEDED(f->CreateBitmapScaler(&sc)) &&
            SUCCEEDED(sc->Initialize(conv.Get(), px, px, WICBitmapInterpolationModeFant)))
            sc->CopyPixels(nullptr, px * 4, bytes, dst);
    }
}

void FileShelf::Add(std::vector<std::wstring>&& paths, bool temp) {
    for (auto& p : paths) {
        if (items_.size() >= kMaxItems) break;
        if (std::any_of(items_.begin(), items_.end(), [&](const ShelfItem& s) { return EqNoCase(s.path, p); })) continue;
        ShelfItem it;
        it.id = nextId_++;
        it.path = std::move(p);
        it.temp = temp;
        WIN32_FILE_ATTRIBUTE_DATA d{};
        if (GetFileAttributesExW(it.path.c_str(), GetFileExInfoStandard, &d)) {
            it.isDir = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            it.size = ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
        }
        LoadIcon(it);
        items_.push_back(std::move(it));
    }
}

void FileShelf::RemoveAt(size_t i, bool deleteTempNow) {
    if (i >= items_.size()) return;
    ShelfItem it = std::move(items_[i]);
    items_.erase(items_.begin() + (ptrdiff_t)i);  // frees its icon pixels
    if (it.temp) {
        if (deleteTempNow) DeleteFileW(it.path.c_str());
        else ScheduleDelete(it.path);
    }
}

void FileShelf::Clear() {
    for (auto& it : items_)
        if (it.temp) DeleteFileW(it.path.c_str());
    items_.clear();
    items_.shrink_to_fit();
}

std::wstring FileShelf::SanitizeName(std::wstring s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) continue;
        out += c;
    }
    if (out.size() > 4 && _wcsicmp(out.c_str() + out.size() - 4, L".zip") == 0) out.resize(out.size() - 4);
    if (out.size() > 100) out.resize(100);
    const wchar_t* trim = L" .";
    out.erase(0, out.find_first_not_of(trim));
    const size_t last = out.find_last_not_of(trim);
    out.erase(last == std::wstring::npos ? 0 : last + 1);
    return out;
}

std::wstring FileShelf::DefaultZipName() { return L"Archive_" + Timestamp(); }

bool FileShelf::RenameZip(size_t i, const std::wstring& baseName) {
    if (i >= items_.size() || !items_[i].IsZip()) return false;
    const std::wstring name = SanitizeName(baseName);
    if (name.empty()) return false;
    const std::wstring& old = items_[i].path;
    const std::wstring dir = old.substr(0, old.find_last_of(L'\\') + 1);
    std::wstring target = dir + name + L".zip";
    if (EqNoCase(target, old)) return true;
    if (Exists(target)) target = UniquePath(dir, name, L".zip");
    if (!MoveFileW(old.c_str(), target.c_str())) return false;
    items_[i].path = target;
    return true;
}

// ---------------------------------------------------------------- zip
bool FileShelf::HasZippable() const {
    return std::any_of(items_.begin(), items_.end(), [](const ShelfItem& s) { return !s.IsZip(); });
}

bool FileShelf::StartZip(const std::wstring& baseName, const std::vector<uint32_t>& onlyIds) {
    if (zipBusy_ || !notify_) return false;
    auto job = std::make_unique<ZipJob>();
    for (auto& it : items_) {
        const bool take = onlyIds.empty() ? !it.IsZip()
                                          : std::find(onlyIds.begin(), onlyIds.end(), it.id) != onlyIds.end();
        if (take) job->inputs.push_back(it.path);
    }
    if (job->inputs.empty()) return false;
    std::wstring name = SanitizeName(baseName);
    if (name.empty()) name = DefaultZipName();
    job->out = UniquePath(TempDir(), name, L".zip");  // temp only: never written next to the originals
    job->hwnd = notify_;
    HANDLE t = (HANDLE)_beginthreadex(nullptr, 0, ZipThread, job.get(), 0, nullptr);
    if (!t) return false;
    job.release();  // owned by the thread now
    CloseHandle(t);
    zipBusy_ = true;
    return true;
}

void FileShelf::OnZipDone(bool ok, const std::wstring& path) {
    zipBusy_ = false;
    if (ok && !path.empty()) {
        Add({path}, true);
        Changed(true);
    } else {
        Changed(false);
    }
}

// ---------------------------------------------------------------- drag out
DWORD FileShelf::DragOut(const std::vector<std::wstring>& paths) {
    std::vector<PCIDLIST_ABSOLUTE> pidls;
    for (auto& p : paths)
        if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(p.c_str())) pidls.push_back(pidl);
    DWORD effect = 0;
    if (!pidls.empty()) {
        ComPtr<IShellItemArray> arr;
        ComPtr<IDataObject> data;
        if (SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)pidls.size(), pidls.data(), &arr)) &&
            SUCCEEDED(arr->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) {
            ComPtr<IDropSource> src;
            src.Attach(new DropSource());
            // COPY only: dragging out must never move or delete the user's originals.
            // SHDoDragDrop (not plain DoDragDrop) builds the shell's own drag image from the files: the real
            // thumbnails, stacked, with a count badge for several files, like dragging out of Explorer.
            const HRESULT hr = SHDoDragDrop(nullptr, data.Get(), src.Get(), DROPEFFECT_COPY, &effect);
            if (hr != DRAGDROP_S_DROP) effect = 0;
        }
    }
    for (auto p : pidls) ILFree(const_cast<PIDLIST_ABSOLUTE>(p));
    return effect;
}

// ---------------------------------------------------------------- delayed temp deletion
void FileShelf::ScheduleDelete(const std::wstring& path) {
    pendingDelete_.push_back(path);
    cleanupTries_ = 0;
    if (notify_) SetTimer(notify_, IDT_SHELF_CLEANUP, 60000, nullptr);  // let the receiving app finish reading
}

void FileShelf::RunCleanup() {
    if (notify_) KillTimer(notify_, IDT_SHELF_CLEANUP);
    std::vector<std::wstring> left;
    for (auto& p : pendingDelete_)
        if (!DeleteFileW(p.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) left.push_back(p);
    pendingDelete_ = std::move(left);
    if (!pendingDelete_.empty() && ++cleanupTries_ < 5 && notify_) SetTimer(notify_, IDT_SHELF_CLEANUP, 60000, nullptr);
    else pendingDelete_.clear();  // stale files are purged at the next start
}

// ---------------------------------------------------------------- screen snip
void FileShelf::DisarmSnip() {
    if (watch_) {
        SetEvent(watch_->cancel);
        watch_.reset();
    }
    snipArmed_ = false;
    if (notify_) KillTimer(notify_, IDT_SHELF_SNIP);
    if (!pendingSnipPng_.empty()) {
        DeleteFileW(pendingSnipPng_.c_str());
        pendingSnipPng_.clear();
    }
}

void FileShelf::StartSnip() {
    if (!notify_) return;
    DisarmSnip();
    auto w = std::make_shared<SnipWatch>();
    w->hwnd = notify_;
    w->dir = ScreenshotsDir();
    if (!w->dir.empty()) w->before = ListImages(w->dir);
    watch_ = w;
    snipArmed_ = true;
    snipUntil_ = GetTickCount64() + 90000;
    if (!w->dir.empty()) {
        auto* holder = new std::shared_ptr<SnipWatch>(w);
        HANDLE t = (HANDLE)_beginthreadex(nullptr, 0, SnipThread, holder, 0, nullptr);
        if (t) CloseHandle(t);
        else delete holder;
    }
    ShellExecuteW(nullptr, L"open", L"ms-screenclip:", nullptr, nullptr, SW_SHOWNORMAL);
}

bool FileShelf::SaveClipboardImageToTemp(std::wstring& outPath) {
    std::vector<BYTE> px;
    int w = 0, h = 0;
    {
        bool open = false;
        for (int i = 0; i < 5 && !(open = OpenClipboard(notify_)); ++i) Sleep(4);
        if (!open) return false;
        HGLOBAL g = GetClipboardData(CF_DIB);
        const BYTE* base = g ? static_cast<const BYTE*>(GlobalLock(g)) : nullptr;
        if (base) {
            const SIZE_T total = GlobalSize(g);
            const auto* bi = reinterpret_cast<const BITMAPINFOHEADER*>(base);
            const bool fmtOk = total >= sizeof(BITMAPINFOHEADER) && bi->biSize >= 40 && bi->biPlanes == 1 &&
                               (bi->biBitCount == 32 || bi->biBitCount == 24) &&
                               (bi->biCompression == BI_RGB || (bi->biCompression == BI_BITFIELDS && bi->biBitCount == 32));
            const LONG ah = bi->biHeight < 0 ? -bi->biHeight : bi->biHeight;
            if (fmtOk && bi->biWidth > 0 && ah > 0 && (LONGLONG)bi->biWidth * ah <= 100000000LL) {
                w = bi->biWidth;
                h = ah;
                const size_t off = bi->biSize + (bi->biCompression == BI_BITFIELDS && bi->biSize == 40 ? 12 : 0);
                const size_t stride = (((size_t)w * bi->biBitCount + 31) / 32) * 4;
                if (total >= off + stride * (size_t)h) {
                    px.resize((size_t)w * h * 4);
                    const bool bottomUp = bi->biHeight > 0;
                    for (int y = 0; y < h; ++y) {
                        const BYTE* s = base + off + stride * (size_t)(bottomUp ? h - 1 - y : y);
                        BYTE* d = px.data() + (size_t)y * w * 4;
                        for (int x = 0; x < w; ++x) {
                            if (bi->biBitCount == 32) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; s += 4; }
                            else { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; s += 3; }
                            d[3] = 255;  // screenshots are opaque; DIB alpha is unreliable
                            d += 4;
                        }
                    }
                }
            }
            GlobalUnlock(g);
        }
        CloseClipboard();
    }
    if (px.empty()) return false;

    const std::wstring path = UniquePath(TempDir(), L"Snip_" + Timestamp(), L".png");
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> st;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> fr;
        ComPtr<IPropertyBag2> pb;
        WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
        ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
             SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
             SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
             SUCCEEDED(enc->Initialize(st.Get(), WICBitmapEncoderNoCache)) &&
             SUCCEEDED(enc->CreateNewFrame(&fr, &pb)) && SUCCEEDED(fr->Initialize(pb.Get())) &&
             SUCCEEDED(fr->SetSize((UINT)w, (UINT)h)) && SUCCEEDED(fr->SetPixelFormat(&pf)) &&
             SUCCEEDED(fr->WritePixels((UINT)h, (UINT)w * 4, (UINT)px.size(), px.data())) &&
             SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
    }  // COM objects released here: the file is flushed and closed
    if (!ok) { DeleteFileW(path.c_str()); return false; }
    outPath = path;
    return true;
}

// ---------------------------------------------------------------- clipboard ring
bool FileShelf::CopyClip(size_t i) {
    if (i >= clips_.size() || !notify_) return false;
    bool open = false;
    for (int t = 0; t < 5 && !(open = OpenClipboard(notify_)); ++t) Sleep(4);
    if (!open) return false;
    const std::wstring& s = clips_[i];
    const size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    bool ok = false;
    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(g)) {
            memcpy(p, s.c_str(), bytes);
            GlobalUnlock(g);
            EmptyClipboard();
            ok = SetClipboardData(CF_UNICODETEXT, g) != nullptr;
        }
        if (!ok) GlobalFree(g);
    }
    CloseClipboard();
    if (ok) selfClipSeq_ = GetClipboardSequenceNumber();  // ignore the update our own write causes
    return ok;
}

void FileShelf::OnClipboardUpdate() {
    if (selfClipSeq_ && GetClipboardSequenceNumber() == selfClipSeq_) return;

    if (snipArmed_) {
        if (GetTickCount64() > snipUntil_) {
            DisarmSnip();
        } else if (pendingSnipPng_.empty() && IsClipboardFormatAvailable(CF_DIB)) {
            // Fallback when Snipping Tool does not auto-save: stage the clipboard image,
            // unless the real screenshot file shows up in the Screenshots folder first.
            std::wstring png;
            if (SaveClipboardImageToTemp(png)) {
                pendingSnipPng_ = png;
                SetTimer(notify_, IDT_SHELF_SNIP, 2500, nullptr);
            }
            return;
        }
    }

    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    static const UINT fmtExclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    static const UINT fmtNoHistory = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    if (IsClipboardFormatAvailable(fmtExclude)) return;  // password managers opt out like this

    bool open = false;
    for (int t = 0; t < 5 && !(open = OpenClipboard(notify_)); ++t) Sleep(4);
    if (!open) return;
    std::wstring text;
    bool skip = false;
    if (HGLOBAL hh = GetClipboardData(fmtNoHistory)) {
        if (const DWORD* v = static_cast<const DWORD*>(GlobalLock(hh))) {
            skip = GlobalSize(hh) >= sizeof(DWORD) && *v == 0;
            GlobalUnlock(hh);
        }
    }
    if (!skip) {
        if (HGLOBAL g = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(g))) {
                const size_t maxc = GlobalSize(g) / sizeof(wchar_t);
                size_t n = 0;
                while (n < maxc && n < kClipMaxChars && p[n]) ++n;  // 1 KB cap per snippet
                text.assign(p, n);
                GlobalUnlock(g);
            }
        }
    }
    CloseClipboard();

    if (text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return;
    if (!clips_.empty() && clips_.front() == text) return;
    clips_.erase(std::remove(clips_.begin(), clips_.end(), text), clips_.end());
    clips_.insert(clips_.begin(), std::move(text));
    if (clips_.size() > kClipSlots) clips_.resize(kClipSlots);
    Changed(false);
}

// ---------------------------------------------------------------- message entry point
bool FileShelf::HandleMessage(UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_SHELF_ZIPDONE: {
            std::unique_ptr<std::wstring> p(reinterpret_cast<std::wstring*>(l));
            OnZipDone(w != 0, p ? *p : std::wstring());
            return true;
        }
        case WM_SHELF_SNIPFILE: {
            std::unique_ptr<std::wstring> p(reinterpret_cast<std::wstring*>(l));
            if (snipArmed_ && p) {
                DisarmSnip();  // also discards a pending clipboard-image fallback
                Add({*p}, false);
                Changed(true);
            }
            return true;
        }
        case WM_CLIPBOARDUPDATE:
            OnClipboardUpdate();
            return true;
        case WM_TIMER:
            if (w == IDT_SHELF_SNIP) {
                KillTimer(notify_, IDT_SHELF_SNIP);
                if (snipArmed_ && !pendingSnipPng_.empty()) {
                    const std::wstring png = pendingSnipPng_;
                    pendingSnipPng_.clear();  // ownership moves to the staged item
                    DisarmSnip();
                    Add({png}, true);
                    Changed(true);
                }
                return true;
            }
            if (w == IDT_SHELF_CLEANUP) {
                RunCleanup();
                return true;
            }
            return false;
        default:
            return false;
    }
}

}  // namespace mydock
