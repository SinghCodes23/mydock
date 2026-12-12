#pragma once
#include <windows.h>

#include <d2d1_1.h>

#include <string>

namespace mydock {

// Outline icons on a 24x24 grid (stroke 1.7, round caps and joins). They are stored as tiny SVG-style
// path strings and turned into ID2D1PathGeometry on first use: no image files, a few hundred bytes each.
enum class IconKind {
    Music,
    Controls,
    Clock,
    Clipboard,
    Tray,
    Magnifier,
    Scissors,
    Zip,
    Bell,
    Copy,
    Clear,
    TrayBox,
    ArrowDown,
    Select,
    Pin,
    Pause,
    Play,
    Battery,
    Prev,
    Shuffle,
    Repeat,
    Lyrics,
    Volume,
    VolumeMute,
    Next,
    BatteryBolt,
    Hourglass,
    Stopwatch,
    Shelf,
    Mic,
    Wifi,
    Bluetooth,
    Lock,
    Gear,
    Moon,
    Gamepad,
    Cup,
    Headphones,
    Bolt,
    Chip,
    Airplane,
    Hotspot,
    Captions,
    Cast,
    Project,
    Count
};

inline constexpr int kIconKinds = (int)IconKind::Count;
inline constexpr float kIconStroke = 1.7f;  // in 24-unit grid space

// Slide id ("music", "controls", ...) -> icon. Returns false for ids without an icon.
bool IconForSlide(const std::wstring& slideId, IconKind& out);

// Accent colour of a slide id (used for the active navigation icon).
D2D1_COLOR_F AccentForSlide(const std::wstring& slideId);

// Builds the stroke-only geometry for an icon. Returns a failure HRESULT when the factory is missing.
HRESULT BuildIconGeometry(ID2D1Factory1* factory, IconKind kind, ID2D1PathGeometry** out);

}  // namespace mydock
