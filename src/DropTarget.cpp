#include "DropTarget.h"

#include <shellapi.h>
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
        return d && d->QueryGetData(&f) == S_OK;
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
        if (!d || FAILED(d->GetData(&f, &stg))) return out;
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
    SetWindowPos(hwnd_, HWND_TOPMOST, x, m.top, w, 1, SWP_NOACTIVATE);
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
