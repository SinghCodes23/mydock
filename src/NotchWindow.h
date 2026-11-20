#pragma once
#include <windows.h>

#include <string>
#include <unordered_set>
#include <vector>

#include "Config.h"
#include "DropTarget.h"
#include "FileShelf.h"
#include "NotchRender.h"
#include "Types.h"

namespace mydock {

// Damped spring. Step() returns true while still moving; once it settles it snaps exactly to
// the target so the render loop can stop completely.
struct Spring {
    float x = 0, v = 0, t = 0;
    float k = 420.f;   // stiffness
    float z = 0.78f;   // damping ratio (<1 = slight overshoot)

    bool Settled() const { return x == t && v == 0.f; }
    void Snap() { x = t; v = 0.f; }
    bool Step(float dt);
};

class NotchWindow final : public IDropSink {
public:
    NotchWindow() = default;
    ~NotchWindow() { Destroy(); }
    NotchWindow(const NotchWindow&) = delete;
    NotchWindow& operator=(const NotchWindow&) = delete;

    bool Create(HINSTANCE hi, const Config& cfg);
    void Destroy();

    void ApplyConfig(const Config& cfg);
    void ApplyGuard(const GuardState& gs);

    // Hooks for later phases (idle-state decorations).
    void SetMic(MicState m);
    void SetTimerText(const std::wstring& t);

    HWND Hwnd() const { return hwnd_; }

    // IDropSink
    void OnDragEnter() override;
    void OnDragLeave() override;
    void OnDrop(std::vector<std::wstring>&& paths) override;
    bool AcceptsDrop() const override;

private:
    struct DockHit {
        DockBtn btn = DockBtn::None;
        int tile = -1;      // absolute item index
        bool close = false;
        int clip = -1;
        bool area = false;  // empty space inside the tile area (starts a marquee selection)
    };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT m, WPARAM w, LPARAM l);

    // geometry / placement
    void ResolveMonitor();
    void Reposition();
    float IdleWidth() const;
    bool CursorOverPill() const;
    bool PointInPill(POINT clientPt) const;

    // state machine
    bool DockMode() const { return !shelf_.Empty() || dragActive_; }  // hard priority override
    bool ActiveIsDock() const;   // dock override, or the dock slide is the current slide
    bool InputDockReady() const; // dock visible, fully open and settled: buttons may be hit
    void Expand();
    void Collapse();
    void Retarget();
    float TargetOpacity() const;
    void UpdateClickThrough();
    void UpdateStrip();
    void EnterDormant();
    void ExitDormant();
    void OnStripEvent(StripEvent e);
    void RebuildSlides();
    void ArmCollapse();

    // input
    void OnMouseMove(int x, int y, WPARAM keys);
    void OnLButtonDown(int x, int y);
    void OnLButtonDblClk(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnWheel(int delta, bool horizontal, bool shift);
    void UpdateHover(int x, int y);
    bool ClearHover();
    DockHit HitDock(int x, int y) const;
    void OnDockButton(DockBtn b);
    void AfterRemove();
    void ClampScroll();
    bool ToPillLocal(int x, int y, float& xl, float& yl) const;
    std::vector<uint32_t> SelectedIds() const;  // in item order
    void PruneSelection();
    void UpdateMarquee(int x, int y);
    void ShowContextMenu();

    // notification visuals (the real source arrives in Phase 4; the right-click menu can test them)
    void NotifyArrived();
    void MarkNotifsRead();
    void ClearNotifs();
    float NotifAge() const;     // seconds since the last arrival
    bool NotifDnd() const { return userDnd_ || guard_.dnd; }
    float GlowTarget() const;
    float BellSwing() const;
    bool NotifBusy() const;
    bool StepNotif(float dt);

    // File Dock actions
    void StartDragOut(int itemIndex);
    void BeginEdit(int mode, const std::wstring& text, uint32_t itemId);
    void EndEdit(bool commit);
    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM vk);
    void OnShelfChanged(bool added);

    // animation / drawing
    void StartAnim();
    void OnAnimTick();
    void RenderNow();
    void UpdateRegion();
    void Invalidate() { if (!animating_) RenderNow(); }
    Scene BuildScene() const;

    HINSTANCE hi_ = nullptr;
    HWND hwnd_ = nullptr;
    Config cfg_;
    GuardState guard_;
    Renderer rend_;
    EdgeStrip strip_;
    FileShelf shelf_;

    int dpi_ = 96;
    int appliedDpi_ = 0;
    RECT monRc_{};
    RECT rgn_{-1, -1, -1, -1};  // last window region applied (pill rect, client px)

    Spring sw_, sh_, sop_, sslide_;

    // notifications
    int unread_ = 0;
    bool notifHist_ = false;    // the list has items (unread or read)
    bool userDnd_ = false;      // Do Not Disturb toggled by the user
    LARGE_INTEGER notifT0_{};   // QPC time of the last arrival (0 = none yet)
    float glow_ = 0.f;          // smoothed corner-glow strength
    bool animating_ = false;
    LARGE_INTEGER lastTick_{};

    bool expanded_ = false;
    bool dragActive_ = false;   // a file is being dragged INTO mydock
    bool draggingOut_ = false;  // a staged file is being dragged OUT of mydock
    bool dormant_ = false;
    bool clickThrough_ = false;
    bool tracking_ = false;
    bool hoverArmed_ = false;

    // rubber-band pull
    bool pressing_ = false;
    bool pulled_ = false;
    int pressY_ = 0;
    float pull_ = 0.f;

    // slides
    std::vector<std::wstring> slideIds_, slideTitles_;
    int slideIndex_ = 0;
    int wheelAccum_ = 0;

    // File Dock UI state
    int dockTab_ = 0;          // 0 = Files, 1 = Clipboard
    int shelfScroll_ = 0;      // first visible tile
    DockBtn hoverBtn_ = DockBtn::None;
    int hoverTile_ = -1;
    bool hoverClose_ = false;
    int hoverClip_ = -1;
    int flashClip_ = -1;
    int pressTile_ = -1;       // tile pressed, may turn into a drag-out
    POINT pressPt_{};
    // selection (item ids) and the click-and-hold rubber-band marquee
    std::unordered_set<uint32_t> sel_;
    std::unordered_set<uint32_t> mqBase_;  // selection kept when Ctrl was held at the start
    bool marquee_ = false;
    float mqX0_ = 0, mqY0_ = 0, mqX1_ = 0, mqY1_ = 0;  // pill-local DIPs
    bool pressCtrl_ = false;
    bool pressWasSelected_ = false;

    // inline zip-name editor (0 none, 1 new zip, 2 rename existing zip)
    int editMode_ = 0;
    std::wstring editText_;
    int editCaret_ = 0;
    bool editSelAll_ = false;
    uint32_t editItemId_ = 0;
    HWND prevFg_ = nullptr;

    MicState mic_ = MicState::None;
    std::wstring timerText_;
};

}  // namespace mydock
