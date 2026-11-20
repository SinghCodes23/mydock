#pragma once
#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "FileShelf.h"
#include "Icons.h"
#include "Types.h"

namespace mydock {

enum class DockBtn { None = -1, TabFiles, TabClip, Zip, Snip, Clear };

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

inline D2D1_RECT_F TabFilesRect() { return {16.f, 10.f, 96.f, 32.f}; }
inline D2D1_RECT_F TabClipRect() { return {100.f, 10.f, 180.f, 32.f}; }
inline D2D1_RECT_F ClearBtn(float w) { return {w - 16.f - 52.f, 10.f, w - 16.f, 32.f}; }
inline D2D1_RECT_F SnipBtn(float w) { D2D1_RECT_F c = ClearBtn(w); return {c.left - 6.f - 48.f, 10.f, c.left - 6.f, 32.f}; }
inline D2D1_RECT_F ZipBtn(float w) { D2D1_RECT_F s = SnipBtn(w); return {s.left - 6.f - 44.f, 10.f, s.left - 6.f, 32.f}; }
inline D2D1_RECT_F Tile(int slot) { float x = 16.f + slot * 79.f; return {x, 40.f, x + 72.f, 128.f}; }
inline D2D1_RECT_F TileClose(int slot) { D2D1_RECT_F t = Tile(slot); return {t.right - 20.f, t.top + 2.f, t.right - 2.f, t.top + 20.f}; }
inline D2D1_RECT_F ClipRow(float w, int i) { float y = 40.f + i * 24.f; return {16.f, y, w - 16.f, y + 22.f}; }
inline D2D1_RECT_F BottomBar(float w) { return {16.f, 133.f, w - 16.f, 157.f}; }
inline bool Contains(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}
}  // namespace layout

struct DockScene {
    const std::vector<ShelfItem>* items = nullptr;
    int scroll = 0;                 // first visible tile
    int tab = 0;                    // 0 = Files, 1 = Clipboard
    const std::vector<std::wstring>* clips = nullptr;
    DockBtn hoverBtn = DockBtn::None;
    int hoverTile = -1;             // absolute item index
    bool hoverClose = false;
    int hoverClip = -1;
    int flashClip = -1;
    const std::unordered_set<uint32_t>* selected = nullptr;  // selected item ids
    int dropLimit = 0;              // drops before a tile leaves the dock (0 = never); drives the dots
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
};

struct Scene {
    float pillW = layout::kIdleW, pillH = layout::kIdleH;
    float progress = 0.f;       // 0 = idle pill, 1 = fully expanded
    float slidePos = 0.f;       // fractional index into slideTitles (scroll animation)
    const std::vector<std::wstring>* slideTitles = nullptr;
    const std::vector<std::wstring>* slideIds = nullptr;
    bool dockOverride = false;  // File Dock hard priority override: dock only, no slides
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
    void Text(const wchar_t* t, UINT32 n, IDWriteTextFormat* f, const D2D1_RECT_F& r, D2D1_COLOR_F c);
    IDWriteTextFormat* MakeFormat(float size, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT a, bool ellipsis);
    ID2D1Bitmap1* Icon(const ShelfItem& it);
    void PruneIcons(const std::vector<ShelfItem>& items);

    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;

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
    Ptr<IDWriteTextFormat> fLabel_, fTitle_, fSmall_, fRow_, fHdr_, fBtn_, fTile_;
    std::unordered_map<uint32_t, IconEntry> icons_;
    Ptr<ID2D1PathGeometry> iconGeo_[kIconKinds];  // built on first use
    Ptr<ID2D1StrokeStyle> iconStroke_;

    float dpi_ = 96.f;
    float opacity_ = 1.f;
};

}  // namespace mydock
