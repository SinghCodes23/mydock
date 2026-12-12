#include <algorithm>
#include "DropTarget.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <string>
#include <windowsx.h>

namespace mydock {
namespace {

class DropTarget final : public IDropTarget {
public:
    explicit DropTarget(IDropSink* sink) : sink_(sink) {}

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&ref_);
        if (!r) delete this;
        return r;
    }

    // IDropTarget
    STDMETHODIMP DragEnter(IDataObject* data, DWORD, POINTL pt, DWORD* effect) override {
        accept_ = HasFiles(data) && sink_->AcceptsDrop();
        *effect = Pick(*effect);
        if (accept_ && *effect != DROPEFFECT_NONE) {
            entered_ = true;
            sink_->OnDragFiles(CountFiles(data));
            sink_->OnDragMove(POINT{pt.x, pt.y});
            sink_->OnDragEnter();
        } else {
            accept_ = false;
        }
        return S_OK;
    }
    STDMETHODIMP DragOver(DWORD, POINTL pt, DWORD* effect) override {
        *effect = accept_ ? Pick(*effect) : DROPEFFECT_NONE;
        if (entered_) sink_->OnDragMove(POINT{pt.x, pt.y});
        return S_OK;
    }
    STDMETHODIMP DragLeave() override {
        if (entered_) sink_->OnDragLeave();
        entered_ = accept_ = false;
        return S_OK;
    }
    STDMETHODIMP Drop(IDataObject* data, DWORD, POINTL pt, DWORD* effect) override {
        const bool wasAccepting = accept_;
        entered_ = accept_ = false;
        *effect = wasAccepting ? Pick(*effect) : DROPEFFECT_NONE;
        std::vector<std::wstring> paths;
        if (wasAccepting && *effect != DROPEFFECT_NONE) paths = Extract(data);
        if (paths.empty()) {
            *effect = DROPEFFECT_NONE;
            sink_->OnDragLeave();
        } else {
            sink_->OnDragMove(POINT{pt.x, pt.y});
            sink_->OnDrop(std::move(paths));
        }
        return S_OK;
    }

private:
    static DWORD Pick(DWORD allowed) {
        if (allowed & DROPEFFECT_COPY) return DROPEFFECT_COPY;  // never move the user's originals
        if (allowed & DROPEFFECT_LINK) return DROPEFFECT_LINK;
        return DROPEFFECT_NONE;
    }
    static bool HasFiles(IDataObject* d) {
        FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        if (d && d->QueryGetData(&f) == S_OK) return true;
        FORMATETC v{(CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        return d && d->QueryGetData(&v) == S_OK;  // virtual files: mail attachments, browser downloads, Office, chat apps
    }
    // Apps that have no file on disk hand over a descriptor list plus the bytes. Save each one into a temp
    // folder so the shelf can treat it like any other file.
    static std::vector<std::wstring> ExtractVirtual(IDataObject* d) {
        std::vector<std::wstring> out;
        static const UINT fmtDesc = RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW);
        static const UINT fmtData = RegisterClipboardFormatW(CFSTR_FILECONTENTS);
        FORMATETC f{(CLIPFORMAT)fmtDesc, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM stg{};
        if (!d || FAILED(d->GetData(&f, &stg))) return out;
        std::vector<std::wstring> names;
        if (auto* g = (FILEGROUPDESCRIPTORW*)GlobalLock(stg.hGlobal)) {
            for (UINT i = 0; i < g->cItems; ++i) names.push_back(g->fgd[i].cFileName);
            GlobalUnlock(stg.hGlobal);
        }
        ReleaseStgMedium(&stg);
        wchar_t tmp[MAX_PATH];
        if (!GetTempPathW(MAX_PATH, tmp)) return out;
        std::wstring dir = std::wstring(tmp) + L"mydock_drop";
        CreateDirectoryW(dir.c_str(), nullptr);
        dir += L"\\" + std::to_wstring(GetTickCount64());
        CreateDirectoryW(dir.c_str(), nullptr);
        for (size_t i = 0; i < names.size(); ++i) {
            std::wstring name = names[i];
            const size_t slash = name.find_last_of(L"\\/");
            if (slash != std::wstring::npos) name = name.substr(slash + 1);  // flat: folders inside a virtual drop become files only
            if (name.empty()) continue;
            FORMATETC c{(CLIPFORMAT)fmtData, nullptr, DVASPECT_CONTENT, (LONG)i, TYMED_ISTREAM | TYMED_HGLOBAL};
            STGMEDIUM sm{};
            if (FAILED(d->GetData(&c, &sm))) continue;
            const std::wstring path = dir + L"\\" + name;
            HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            bool ok = false;
            if (h != INVALID_HANDLE_VALUE) {
                if (sm.tymed == TYMED_ISTREAM && sm.pstm) {
                    BYTE buf[64 * 1024];
                    ULONG n = 0;
                    ok = true;
                    while (SUCCEEDED(sm.pstm->Read(buf, sizeof(buf), &n)) && n) {
                        DWORD wr = 0;
                        if (!WriteFile(h, buf, n, &wr, nullptr)) { ok = false; break; }
                    }
                } else if (sm.tymed == TYMED_HGLOBAL && sm.hGlobal) {
                    const SIZE_T sz = GlobalSize(sm.hGlobal);
                    if (void* p = GlobalLock(sm.hGlobal)) {
                        DWORD wr = 0;
                        ok = WriteFile(h, p, (DWORD)sz, &wr, nullptr) != 0;
                        GlobalUnlock(sm.hGlobal);
                    }
                }
                CloseHandle(h);
            }
            ReleaseStgMedium(&sm);
            if (ok) out.push_back(path); else DeleteFileW(path.c_str());
        }
        return out;
    }
    static int CountFiles(IDataObject* d) {  // 0 when the source does not hand out the list up front
        FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM stg{};
        if (!d || FAILED(d->GetData(&f, &stg))) return 0;
        int n = 0;
        if (HDROP h = (HDROP)GlobalLock(stg.hGlobal)) {
            n = (int)DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0);
            GlobalUnlock(stg.hGlobal);
        }
        ReleaseStgMedium(&stg);
        return n;
    }
    static std::vector<std::wstring> Extract(IDataObject* d) {
        std::vector<std::wstring> out;
        FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM stg{};
        if (!d || FAILED(d->GetData(&f, &stg))) return ExtractVirtual(d);
        if (HDROP h = (HDROP)GlobalLock(stg.hGlobal)) {
            UINT n = DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < n; ++i) {
                UINT len = DragQueryFileW(h, i, nullptr, 0);
                if (!len) continue;
                std::wstring p(len, L'\0');
                DragQueryFileW(h, i, p.data(), len + 1);
                out.push_back(std::move(p));
            }
            GlobalUnlock(stg.hGlobal);
        }
        ReleaseStgMedium(&stg);
        if (out.empty()) return ExtractVirtual(d);
        return out;
    }

    LONG ref_ = 1;
    IDropSink* sink_;
    bool accept_ = false;
    bool entered_ = false;
};

constexpr wchar_t kStripClass[] = L"MyDockEdgeStrip";
constexpr float kStripWidthDip = 360.f;

}  // namespace

bool RegisterDropWindow(HWND hwnd, IDropSink* sink) {
    auto* t = new DropTarget(sink);
    HRESULT hr = RegisterDragDrop(hwnd, t);
    t->Release();  // the OLE registration holds its own reference
    return SUCCEEDED(hr);
}

void RevokeDropWindow(HWND hwnd) {
    if (hwnd) RevokeDragDrop(hwnd);
}

// ------------------------------------------------------------------ EdgeStrip
bool EdgeStrip::Create(HINSTANCE hi, IDropSink* sink, std::function<void(StripEvent)> onEvent) {
    onEvent_ = std::move(onEvent);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = kStripClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            kStripClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hi, this);
    if (!hwnd_) return false;
    SetLayeredWindowAttributes(hwnd_, 0, 1, LWA_ALPHA);  // alpha = 1/255, still hit-testable
    return RegisterDropWindow(hwnd_, sink);
}

void EdgeStrip::Destroy() {
    if (!hwnd_) return;
    RevokeDropWindow(hwnd_);
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    visible_ = false;
}

void EdgeStrip::Place(const RECT& m, int dpi, int offsetXDip) {
    if (!hwnd_) return;
    const float s = dpi / 96.f;
    const int w = (int)(kStripWidthDip * s + 0.5f);
    const int monW = m.right - m.left;
    const int x = m.left + (monW - w) / 2 + (int)(offsetXDip * s + (offsetXDip < 0 ? -0.5f : 0.5f));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, m.top, w, std::max(3, (int)(3 * s + 0.5f)), SWP_NOACTIVATE);  // 3 dip tall: easy to land on, still clear of the tabs
}

void EdgeStrip::Show(bool show) {
    if (!hwnd_ || show == visible_) return;
    visible_ = show;
    ShowWindow(hwnd_, show ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (show) Raise();
}

void EdgeStrip::Raise() {
    if (hwnd_ && visible_)
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

LRESULT CALLBACK EdgeStrip::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    }
    auto* self = reinterpret_cast<EdgeStrip*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (self) {
        switch (m) {
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_MOUSEMOVE:
                if (!self->tracking_) {
                    TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
                    TrackMouseEvent(&t);
                    self->tracking_ = true;
                }
                if (self->onEvent_) self->onEvent_(StripEvent::Hover);
                return 0;
            case WM_MOUSELEAVE:
                self->tracking_ = false;
                if (self->onEvent_) self->onEvent_(StripEvent::Leave);
                return 0;
            case WM_LBUTTONDOWN:
                if (self->onEvent_) self->onEvent_(StripEvent::Click);
                return 0;
            default:
                break;
        }
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace mydock
