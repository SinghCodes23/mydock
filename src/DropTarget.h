#pragma once
#include <windows.h>
#include <ole2.h>

#include <functional>
#include <string>
#include <vector>

namespace mydock {

// Receiver of drag-and-drop events (implemented by NotchWindow).
struct IDropSink {
    virtual void OnDragEnter() = 0;  // CF_HDROP payload entered a registered window
    virtual void OnDragLeave() = 0;
    virtual void OnDrop(std::vector<std::wstring>&& paths) = 0;
    virtual bool AcceptsDrop() const = 0;  // false while hidden or while we are the drag source
    virtual void OnDragFiles(int /*count*/) {}      // number of files being dragged (0 = unknown), sent before OnDragEnter
    virtual void OnDragMove(POINT /*screen*/) {}    // cursor position while dragging and at the drop

protected:
    ~IDropSink() = default;
};

// Registers hwnd with RegisterDragDrop using a CF_HDROP-only IDropTarget forwarding to sink.
bool RegisterDropWindow(HWND hwnd, IDropSink* sink);
void RevokeDropWindow(HWND hwnd);

enum class StripEvent { Hover, Leave, Click };

// A 1px tall, nearly invisible (alpha 1/255) topmost window at the top-centre of the monitor.
// It is NOT click-through (no WS_EX_TRANSPARENT), so it stays a valid OLE drop target even while
// the pill itself is click-through or the foreground app is fullscreen.
class EdgeStrip {
public:
    bool Create(HINSTANCE hi, IDropSink* sink, std::function<void(StripEvent)> onEvent);
    void Destroy();
    void Place(const RECT& monitorRect, int dpi, int offsetXDip);
    void Show(bool show);
    void Raise();
    bool Visible() const { return visible_; }

private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);

    HWND hwnd_ = nullptr;
    bool visible_ = false;
    bool tracking_ = false;
    std::function<void(StripEvent)> onEvent_;
};

}  // namespace mydock
