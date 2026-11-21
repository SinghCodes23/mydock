#pragma once
#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "FileShelf.h"
#include "Icons.h"
#include "Types.h"

namespace mydock {

enum class DockBtn { None = -1, Zip, Snip, Clear, Select, Pause, Clip };

// All geometry below is in DIPs. Pill-local coordinates have their origin at the pill's
// top-left; the pill is horizontally centred inside the (fixed size) window.
namespace layout {
inline constexpr float kWinW = 440.f;   // window = largest pill the animation can reach
inline constexpr float kWinH = 190.f;
inline constexpr float kIdleW = 150.f;
inline constexpr float kIdleH = 34.f;
inline constexpr float kExpW = 420.f;
inline constexpr float kExpH = 172.f;
inline constexpr int kTiles = 5;        // visible file tiles
inline constexpr int kIconDip = 32;

// Header buttons sit left of the bell (top-right corner of every slide).
inline D2D1_RECT_F ClearBtn(float w) { const float r = w - 52.f; return {r - 24.f, 10.f, r, 32.f}; }
inline D2D1_RECT_F SnipBtn(float w) { D2D1_RECT_F c = ClearBtn(w); return {c.left - 4.f - 24.f, 10.f, c.left - 4.f, 32.f}; }
inline D2D1_RECT_F ZipBtn(float w) { D2D1_RECT_F s = SnipBtn(w); return {s.left - 4.f - 24.f, 10.f, s.left - 4.f, 32.f}; }
inline D2D1_RECT_F SelectBtn(float w) { D2D1_RECT_F z = ZipBtn(w); return {z.left - 4.f - 24.f, 10.f, z.left - 4.f, 32.f}; }

// The clipboard slide holds two halves that trade width: view 0 = clipboard only, 1 = split, 2 = shelf only.
struct DeckRegions {
    float split;       // x of the divider between the halves
    float cx0, cx1;    // clipboard content span
    float sx0, sx1;    // shelf content span (empty when sx0 >= sx1)
};
inline DeckRegions Deck(float w, float view) {
    const float f = view <= 1.f ? 1.f - 0.5f * view : 0.5f * (2.f - view);  // clipboard share of the width
    const float split = w * f;
    return {split, 16.f, split - 8.f - 8.f * f, split + 8.f + 8.f * (1.f - f), w - 16.f};
}
inline int TilesFit(float sx0, float sx1) { return std::max(1, (int)((sx1 - sx0 + 7.f) / 79.f)); }
inline D2D1_RECT_F TileIn(float sx0, int slot) { float x = sx0 + slot * 79.f; return {x, 40.f, x + 72.f, 122.f}; }
inline D2D1_RECT_F TileCloseIn(float sx0, int slot) { D2D1_RECT_F t = TileIn(sx0, slot); return {t.right - 20.f, t.top + 2.f, t.right - 2.f, t.top + 20.f}; }
// Clipboard list: rows of different height scroll vertically inside y 40..124.
inline constexpr float kClipTop = 40.f, kClipBottom = 124.f, kClipGap = 2.f;
inline float ClipRowH(const ClipEntry& e) { return e.image ? 40.f : 19.f; }
inline float ClipY(const std::vector<ClipEntry>& c, size_t i) {  // content-space top of row i
    float y = 0.f;
    for (size_t k = 0; k < i && k < c.size(); ++k) y += ClipRowH(c[k]) + kClipGap;
    return y;
}
inline float ClipContentH(const std::vector<ClipEntry>& c) { return c.empty() ? 0.f : ClipY(c, c.size()) - kClipGap; }
inline D2D1_RECT_F ClipRowIn(float cx0, float cx1, const std::vector<ClipEntry>& c, size_t i, float scroll) {
    const float y = kClipTop + ClipY(c, i) - scroll;
    return {cx0, y, cx1, y + ClipRowH(c[i])};
}
inline D2D1_RECT_F ClipPinIn(const D2D1_RECT_F& r) { const float cy = (r.top + r.bottom) * 0.5f; return {r.right - 24.f, cy - 10.f, r.right - 4.f, cy + 10.f}; }
inline constexpr float kHdrX = 42.f;  // header text starts here on the shelf slide and in the clipboard panel
inline D2D1_RECT_F ClipIconBtn() { return {10.f, 10.f, 34.f, 32.f}; }  // top-left of the shelf slide: opens the clipboard panel
inline D2D1_RECT_F PauseBtn(float x0) { return {x0 + 74.f, 10.f, x0 + 98.f, 32.f}; }
inline bool PauseVisible(const DeckRegions& r) { return r.cx1 - r.cx0 > 126.f; }
inline D2D1_RECT_F BottomBarIn(float sx0, float sx1) { return {sx0, 129.f, sx1, 145.f}; }
inline bool Contains(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
}  // namespace layout

struct RippleDraw {  // a drop ripple: pill-local DIP origin and age in seconds
    float x = 0.f, y = 0.f, age = 0.f;
};

struct DockScene {
    const std::vector<ShelfItem>* items = nullptr;
    float chipShift = 0.f;          // header buttons slide left to make room for the notification chip
    float hintA = 1.f;              // the how-to hint under the shelf: shows briefly, then on hover
    float scrollPx = 0.f;           // shelf scroll offset in DIPs (smooth)
    float view = 0.f;               // 0 = clipboard, 1 = split, 2 = shelf (animated)
    const std::vector<ClipEntry>* clips = nullptr;
    float clipScroll = 0.f;         // clipboard list scroll offset in DIPs (smooth)
    bool clipPaused = false;
    bool flashPasted = false;       // the flashing row says "Pasted" instead of "Copied"
    bool hoverClipPin = false;
    bool panel = false;             // drawn as the clipboard panel (full width, over the shelf)
    float clipOpen = 0.f;           // 0..1 how far the panel is open
    DockBtn hoverBtn = DockBtn::None;
    int hoverTile = -1;             // absolute item index
    bool hoverClose = false;
    int hoverClip = -1;
    int flashClip = -1;
    const std::unordered_set<uint32_t>* selected = nullptr;  // selected item ids
    int dropLimit = 0;              // drops before a tile leaves the dock (0 = never); drives the dots
    bool selectMode = false;        // Select button on: a click toggles a tile, checkboxes show
    bool dragging = false;          // selected tiles are being dragged out (dimmed)
    bool marquee = false;           // rubber-band selection rectangle active
    D2D1_RECT_F marqueeRect{};      // pill-local DIPs
    bool zipBusy = false;
    bool snipArmed = false;
    bool zippable = false;
    int edit = 0;                   // 0 none, 1 name for a new zip, 2 renaming a zip
    const std::wstring* editText = nullptr;
    int editCaret = 0;
    bool editSelAll = false;
    // drop box look
    int dragCount = 0;              // files in the drag that is hovering (0 = unknown)
    float dragAnim = 0.f;           // 0..1, eases in while a file drag is over the pill
    float cursorX = -1.f, cursorY = -1.f;  // pill-local DIPs, -1 = unknown
    float timeSec = 0.f;            // drives the marching dashes
    std::vector<RippleDraw> ripples;
    std::vector<std::pair<uint32_t, float>> lands;  // item id -> landing scale (0.55 -> 1 with a settle)
};

// One line of the notification list (the real Windows source arrives in Phase 4).
struct NotifLine {
    std::wstring app, title;
    std::wstring target;     // exe path or shell:AppsFolder URI of the source app (click opens it)
    bool read = false;
    uint32_t iconKey = 0;    // 0 = no icon
    std::shared_ptr<const std::vector<uint32_t>> icon;  // 32x32 premultiplied BGRA
};

struct Scene {
    float pillW = layout::kIdleW, pillH = layout::kIdleH;
    float progress = 0.f;       // 0 = idle pill, 1 = fully expanded
    const std::wstring* clockText = nullptr;  // idle pill clock "HH:MM" (nullptr = show the name)
    const std::wstring* clockPrev = nullptr;
    float clockRoll = 1.f;      // 0..1 digit roll progress
    float contentGate = 1.f;    // 0..1: content fades in 90 ms after the pill starts to open
    float slidePos = 0.f;       // fractional index into slideTitles (scroll animation)
    const std::vector<std::wstring>* slideTitles = nullptr;
    const std::vector<std::wstring>* slideIds = nullptr;
    const std::wstring* debugText = nullptr;  // FPS / gesture readout (right-click > Show FPS)
    const NotifLine* logo = nullptr;  // newest unread notification's app logo: idle preview, then the chip beside the bell
    float logoA = 0.f, logoShrink = 0.f;
    float idleExt = 0.f;        // extra idle width (both sides together) while a notification preview shows
    int shelfCount = 0;         // files staged on the shelf (idle pill shows a tray + count)
    bool dragHot = false;       // a file drag is over the pill / edge strip
    DockScene dock;
    MicState mic = MicState::None;
    const std::wstring* timerText = nullptr;
    // notifications (visual state only)
    int unread = 0;             // unread notifications
    bool notifHist = false;     // the list holds older items (dim bell)
    bool dnd = false;           // Do Not Disturb: orange ball instead of the corner glow
    float glow = 0.f;           // corner glow strength 0..~0.35
    float bellRot = 0.f;        // bell swing, radians
    float notifOpen = 0.f;      // 0..1: the notification list is sliding over the slides
    const std::vector<NotifLine>* notifs = nullptr;
    float notifScroll = 0.f;    // first visible row (fractional)
};

class Renderer {
public:
    ~Renderer() { Release(); }

    bool Init(HWND hwnd, int dpi);
    void Release();
    bool Valid() const { return swap_ != nullptr; }

    void SetOpacity(float o);
    // false => the device was lost; resources were released and must be re-created with Init().
    bool Render(const Scene& s);

private:
    void Draw(const Scene& s);
    void DrawDock(float w, float h, float a, const DockScene& d);
    // Outline icon from the 24x24 grid, centred on (cx, cy) with the given edge length in DIPs.
    void DrawIcon(IconKind kind, float cx, float cy, float size, D2D1_COLOR_F color, float strokeScale = 1.f,
                  float rot = 0.f, float ox = 12.f, float oy = 12.f);  // rot: radians about (ox, oy) in 24-grid units
    bool EnsureGlow();
    void DrawClock(float x0, float x1, float h, const std::wstring& cur, const std::wstring& prev, float roll, float a);
    float clockDigitW_ = 0.f, clockColonW_ = 0.f;
    bool EnsureSpot();
    bool EnsureFade();
    void EdgeFade(float x0, float x1, float y0, float y1, bool toRight, float a);  // matte-black fade: content melts into the pill
    ID2D1StrokeStyle* DashStyle(float timeSec);
    void Text(const wchar_t* t, UINT32 n, IDWriteTextFormat* f, const D2D1_RECT_F& r, D2D1_COLOR_F c);
    IDWriteTextFormat* MakeFormat(float size, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT a, bool ellipsis);
    ID2D1Bitmap1* Icon(const ShelfItem& it);
    ID2D1Bitmap1* ClipThumb(const ClipEntry& e);
    void PruneClipThumbs(const std::vector<ClipEntry>& clips);
    void EdgeFadeV(float x0, float x1, float y0, float y1, bool toBottom, float a);
    void DrawAppIcon(const NotifLine& n, float cx, float cy, float size, float alpha);
    void PruneIcons(const std::vector<ShelfItem>& items);

    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;

    std::unordered_map<uint32_t, Ptr<ID2D1Bitmap1>> clipThumbs_;
    struct IconEntry { int px = 0; Ptr<ID2D1Bitmap1> bmp; };

    Ptr<ID3D11Device> d3d_;
    Ptr<IDXGISwapChain1> swap_;
    Ptr<ID2D1Factory1> d2dFactory_;
    Ptr<ID2D1Device> d2dDevice_;
    Ptr<ID2D1DeviceContext> dc_;
    Ptr<IDCompositionDesktopDevice> dcomp_;
    Ptr<IDCompositionTarget> target_;
    Ptr<IDCompositionVisual2> visual_;
    Ptr<IDCompositionEffectGroup> effect_;
    Ptr<IDWriteFactory> dw_;
    Ptr<IDWriteInlineObject> ellipsis_;
    Ptr<ID2D1SolidColorBrush> brush_;
    Ptr<ID2D1Bitmap1> noise_;
    Ptr<ID2D1BitmapBrush1> noiseBrush_;
    Ptr<ID2D1RadialGradientBrush> glowBrush_;  // warm orange, centre -> clear
    Ptr<ID2D1LinearGradientBrush> fadeBrush_;  // fading previews at the edges of the halves and the shelf
    Ptr<ID2D1RadialGradientBrush> spotBrush_;  // white light that follows the cursor over the drop box
    Ptr<ID2D1StrokeStyle> dashStyle_[20];      // marching dashes, one style per offset step
    Ptr<IDWriteTextFormat> fLabel_, fTitle_, fSmall_, fRow_, fHdr_, fBtn_, fTile_;
    std::unordered_map<uint32_t, IconEntry> icons_;
    std::unordered_map<uint32_t, Ptr<ID2D1Bitmap1>> appIcons_;  // notification app logos by key
    Ptr<ID2D1PathGeometry> iconGeo_[kIconKinds];  // built on first use
    Ptr<ID2D1StrokeStyle> iconStroke_;

    float dpi_ = 96.f;
    float opacity_ = 1.f;
};

}  // namespace mydock
