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
#include "Lyrics.h"
#include "MediaSession.h"
#include "Types.h"

namespace mydock {

enum class DockBtn { None = -1, Zip, Snip, Clear, Select, Pause, Clip };

// All geometry below is in DIPs. Pill-local coordinates have their origin at the pill's
// top-left; the pill is horizontally centred inside the (fixed size) window.
namespace layout {
inline constexpr float kWinW = 680.f;   // window = largest pill the animation can reach
inline constexpr float kWinH = 350.f;
inline constexpr float kIdleW = 150.f;
inline constexpr float kIdleH = 34.f;
inline constexpr float kExpW = 420.f;
inline constexpr float kExpH = 172.f;
inline constexpr float kCompactW = 300.f;  // the Music slide with nothing playing: just the time, the date and the icons
inline constexpr float kCompactH = 112.f;
// Music slide (playing) layout, in slide-local DIPs. The window uses the same numbers for hit-testing.
// The player column is 420 wide, narrowing to 364 while the lyrics panel (276) is open beside it.
inline constexpr float kPlayerW = 420.f, kPlayerWLyr = 364.f, kLyricsPanelW = 276.f;
inline constexpr float kMedArtX = 22.f, kMedArtY = 18.f, kMedArtS = 64.f, kMedTextX = 100.f;
inline constexpr float kMedBarY = 98.f, kMedCtlY = 126.f, kMedAuxY = 59.f, kMedCtlGap = 46.f;
inline float PlayerW(float lyrA) { return kPlayerW + (kPlayerWLyr - kPlayerW) * (lyrA < 0.f ? 0.f : (lyrA > 1.f ? 1.f : lyrA)); }
inline float MediaBarX0() { return 64.f; }
inline float MediaBarX1(float pw) { return pw - 64.f; }
// Slots: 0 lyrics and 6 volume sit on the artist row at the right; 1 shuffle, 2 previous, 3 play/pause, 4 next, 5 repeat
// make the centred core row.
inline float MediaCtlX(float pw, int i) {
    if (i == 0) return pw - 62.f;
    if (i == 6) return pw - 34.f;
    return pw * 0.5f + (float)(i - 3) * kMedCtlGap;
}
inline float MediaCtlY(int i) { return (i == 0 || i == 6) ? kMedAuxY : kMedCtlY; }
inline float VolX0(float pw) { return MediaCtlX(pw, 1) - 8.f; }  // the volume slider opens over the core row
inline float VolTrackX0(float pw) { return VolX0(pw) + 34.f; }  // the mute button takes the left end
inline float VolX1(float pw) { return MediaCtlX(pw, 5) + 8.f; }
// Source pills (several players): a row under the artist, left of the lyrics/volume icons
inline constexpr float kMedSrcY = 71.f, kMedSrcH = 17.f, kMedSrcGap = 6.f;
inline float MediaSrcW(float pw, int n) { return ((pw - 80.f - kMedTextX) - (float)(n - 1) * kMedSrcGap) / (float)n; }
inline float MediaSrcX(float pw, int n, int i) { return kMedTextX + (float)i * (MediaSrcW(pw, n) + kMedSrcGap); }
// Timer slide layout (pill-local, w = pill width): mode switch, big digits, presets or progress bar, then controls
inline constexpr float kTmSegCy = 21.f, kTmSegW = 216.f, kTmSegH = 22.f, kTmDigY0 = 34.f, kTmDigY1 = 80.f, kTmRowY = 94.f, kTmCtlY = 126.f;
inline constexpr float kTmChipW = 46.f, kTmChipH = 20.f, kTmChipGap = 8.f;
inline float TmChipX(float w, int i) { return w * 0.5f - (4 * kTmChipW + 3 * kTmChipGap) * 0.5f + (float)i * (kTmChipW + kTmChipGap); }  // left edge
inline float TmCtlX(float w, int i) { return w * 0.5f + (float)(i - 1) * 92.f; }  // 0 reset, 1 play, 2 +1 min
inline constexpr int kTmPresets[4] = {5, 10, 25, 45};
// Lyrics panel rows (pill-local): x from the player column's edge, vertical centre and row pitch
inline constexpr float kLyrCy = 74.f, kLyrRow = 25.f;
inline float LyricsX0(float pw) { return pw + 16.f; }
inline float LyricsX1(float w) { return w - 20.f; }
// Nav icon metrics: full size on every slide, a bit smaller (and tucked in) while the pill is the compact home view.
struct NavMetrics { float gap, size, fromBottom; };
inline NavMetrics NavFor(float pillW) {
    float t = (pillW - kCompactW) / (kExpW - kCompactW);
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    t = t * t * (3.f - 2.f * t);
    return {24.f + 5.f * t, 13.f + 3.5f * t, 17.f - 2.f * t};
}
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
inline constexpr float kHdrX = 66.f;  // header text starts here on the shelf slide and in the clipboard panel
inline D2D1_RECT_F ClipIconBtn() { return {34.f, 10.f, 58.f, 32.f}; }  // top-left of the shelf slide: opens the clipboard panel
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
    std::wstring app, title, body;  // body: the message text for the banner preview (may be empty)
    std::wstring target;     // exe path or shell:AppsFolder URI of the source app (click opens it)
    bool read = false;
    uint32_t winId = 0;
    long long when = 0;      // time(nullptr) when it arrived ("2m" in the list)      // Windows' id (0 = not from Windows): a dismissal there removes this line
    uint32_t iconKey = 0;    // 0 = no icon
    std::shared_ptr<const std::vector<uint32_t>> icon;  // 32x32 premultiplied BGRA
};

// ---- launcher layout (pill-local DIP), shared by the renderer and the hit tests ----
inline constexpr float kNotifRowH = 54.f;  // one row of the notification centre
constexpr float kNotifTop = 44.f;
// Control Center slide (pill-local DIPs, shared with the hit test): volume, live numbers, two rows of seven tiles
constexpr float kCtrlVolY = 38.f, kCtrlStatsY = 60.f, kCtrlTileW = 56.f, kCtrlTileH = 32.f, kCtrlGap = 8.f, kCtrlRowY0 = 76.f, kCtrlRowGap = 5.f, kCtrlVolPad = 62.f;
constexpr int kCtrlCols = 6, kCtrlTiles = 12;
inline float CtrlTileX(float w, int col) { return (w - (kCtrlCols * kCtrlTileW + (kCtrlCols - 1) * kCtrlGap)) * 0.5f + (float)col * (kCtrlTileW + kCtrlGap); }
inline float CtrlTileY(int row) { return kCtrlRowY0 + (float)row * (kCtrlTileH + kCtrlRowGap); }
constexpr float kCtrlAppY0 = 88.f, kCtrlAppStep = 19.f;
constexpr float kNotifH = 236.f;  // the pill's height while the list is open
constexpr float kLnW = 560.f;  // the launcher stretches the notch sideways: a long bar with the list underneath
inline constexpr float kLnPadX = 16.f, kLnBarY0 = 12.f, kLnBarH = 32.f;
inline constexpr float kLnRowY0 = 54.f, kLnRowH = 34.f;
inline constexpr int kLnRowsVis = 7;  // rows shown at once; the list scrolls past them
inline constexpr float kLnTileW = 84.f, kLnTileY0 = 58.f, kLnTileH = 58.f;
inline float LnTileX(float w, int i, int n) { return (w - kLnTileW * (float)n) * 0.5f + kLnTileW * (float)i; }
// the pill's height for what it shows: grows and shrinks with the results
inline float LnHeight(bool empty, int nRecent, int nRows) {
    if (empty) return nRecent > 0 ? 128.f : 84.f;
    return nRows <= 0 ? 100.f : kLnRowY0 + kLnRowH * (float)std::min(nRows, kLnRowsVis) + 12.f;
}

// One row of the notification centre: a single notification, the head of a stack of the same app's notifications, or a child of an open stack.
struct CtrlApp { std::wstring name, exe; unsigned mb = 0; };
struct NRow {
    size_t ni = 0;      // index into the notification list (the newest of the stack for a head)
    int kind = 0;       // 0 single, 1 stack head, 2 child of an open stack
    int count = 1;      // stack head: how many notifications are in the stack
    bool open = false;  // stack head: expanded
};

struct LaunchRow {
    std::wstring title, sub;
    std::wstring tag;   // small label at the right: App, Folder, File, Setting ...
    int kind = 0;       // LKind
    int cmd = 0;
    int section = 0;    // empty state: 0 = recent app tile, 1 = power chip
    NotifLine icon;     // apps only
    std::wstring act;   // the selected row's Tab hint ("Tab for actions") or the chosen action
    bool actOn = false; // an action is chosen: Enter runs it
};

struct Scene {
    float pillW = layout::kIdleW, pillH = layout::kIdleH;
    float progress = 0.f;       // 0 = idle pill, 1 = fully expanded
    const std::wstring* clockText = nullptr;  // idle pill clock "HH:MM" (nullptr = show the name)
    const std::wstring* clockPrev = nullptr;
    float clockRoll = 1.f;      // 0..1 digit roll progress
    const std::wstring* dateText = nullptr;  // "Sunday, 22 November 2026" for the home view
    bool homeIdle = false;      // Music slide with nothing playing: draw the big clock + date
    float contentGate = 1.f;    // 0..1: content fades in 90 ms after the pill starts to open
    float slidePos = 0.f;       // fractional index into slideTitles (scroll animation)
    const std::vector<std::wstring>* slideTitles = nullptr;
    const std::vector<std::wstring>* slideIds = nullptr;
    const std::wstring* debugText = nullptr;  // FPS / gesture readout (right-click > Show FPS)
    float bannerP = 0.f;        // 0..1: the idle pill has grown into the notification card
    int bannerMode = 0;         // 0 sender + message, 1 sender + app name, 2 logo only
    const NotifLine* logo = nullptr;  // newest unread notification's app logo: idle preview, then the chip beside the bell
    float logoA = 0.f, logoShrink = 0.f;
    float idleExt = 0.f;        // extra idle width (both sides together) while a notification preview shows
    int batPct = -1;            // battery percent for the home view, -1 = no battery
    bool batAc = false;
    bool micro = false;         // browser sliver: draw only the plain black pill, none of the idle content
    float launchA = 0.f;                          // 0..1: the launcher covering the slide
    const std::vector<LaunchRow>* launchRows = nullptr;
    const std::wstring* launchText = nullptr;
    int launchCaret = 0;
    float launchSel = 0.f;                        // eased selection (a row index)
    float launchScroll = 0.f;                     // eased first visible row
    bool launchEmpty = true;                      // nothing typed yet: recents + power row
    int launchConfirm = -1;                       // row waiting for a second Enter
    float launchAge = 10.f;                       // seconds since it opened (stagger)
    float launchPop = 10.f;                       // seconds since the row set changed
    float shelfPop = 10.f;      // seconds since a file landed on the shelf (drives the icon's little bounce)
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
    const MediaInfo* media = nullptr;
    const std::vector<MediaSource>* srcs = nullptr;  // every open player (pills show when there are two or more)  // now playing (null = nothing: the Music slide is the clock)
    int64_t mediaPosMs = 0;
    const std::vector<LyricLine>* lyrics = nullptr;
    LyricsState lyrState = LyricsState::None;
    float lyrA = 0.f;           // lyrics panel open amount 0..1
    float lyrScroll = 0.f;      // fractional index of the line in the middle
    float tmAlert = -1.f;                 // timer finished: seconds since, -1 = none
    bool mediaOn = false;                 // a track is active (the plain clock label stays out of the way, also while expanding)
    bool tmActive = false;                // a timer / stopwatch is running or paused mid-way
    bool tmEditing = false;               // typing a time
    int tmMode = 0;                       // 0 timer, 1 stopwatch, 2 focus
    float tmSegPos = 0.f;                 // eased position of the mode switch's highlight, 0..2
    int focusPhase = 0, focusRound = 1;   // 0 focus, 1 break, 2 long break; round 1..4
    const std::wstring* tmText = nullptr; // the big digits
    float tmFrac = 0.f;                   // timer: remaining fraction (progress bar)
    bool tmRunning = false, tmStarted = false;
    int tmPreset = -1;                    // index into kTmPresets matching the total, or -1
    float tmDone = 0.f;                   // 1 right at the finish, decaying
    float muteA = 0.f;          // 0..1 eased: how muted the volume is (drives the icon fold and squeeze)
    float mediaVolA = 0.f;      // volume slider open amount 0..1
    float mediaVol = 1.f;       // 0..1; negative = unknown (button dimmed)
    float acc[3] = {0.f, 0.f, 0.f};  // album colour (0..1 rgb) for glows
    float accA = 0.f;           // how much of it is present (eases in and out)
    bool lyricsOn = false;      // lyrics mode: the idle pill shows the current line
    const std::wstring* idleLyric = nullptr;      // current / previous line and the roll between them
    const std::wstring* idleLyricPrev = nullptr;
    float idleLyricRoll = 1.f;
    const std::wstring* prevTitle = nullptr;   // the track that just left (needle-drop roll)
    const std::wstring* prevArtist = nullptr;
    float sinceTrack = 10.f;    // seconds since the track / cover last changed (flip animation on the music slide)
    float vinylSwap = 1.f;      // 0 = old label, 1 = new label (the swap happens mid-spin)
    float trackRoll = 1.f;      // 0 -> 1 as the new title slides in
    float trackPulse = 0.f;     // 1 right as the track changes, decaying: a one-off glow pulse in the new colour
    float lyricPulse = 0.f;     // 1 right as a new line arrives, decaying
    float playA = 1.f;          // 1 playing, 0 paused (bars and glow fade)
    float vinylDeg = 0.f;       // record rotation
    float level = 0.f;          // playing app's output level 0..1 (bars)
    bool levelOk = false;       // a meter is attached
    float musicT = 0.f;         // seconds, for the bars' motion
    bool musicIdle = false;     // collapsed pill while music plays: art, title, bars
    bool hideIdle = false;      // fullscreen fade-out: draw no idle content
    bool mini = false;          // fullscreen mini pill: just the swinging bell
    const std::wstring* toastText = nullptr;  // short line in the widened idle pill (copied, battery)
    float toastA = 0.f;
    int toastIcon = 0;          // IconKind
    bool toastWarn = false;     // orange
    int toastKind = 0;          // 1 = the premium Copied toast
    const std::wstring* toastSub = nullptr;  // grey peek of what was copied
    float toastAge = 0.f;       // seconds since the toast started
    float notifOpen = 0.f;      // 0..1: the notification list is sliding over the slides
    const std::vector<NotifLine>* notifs = nullptr;
    const std::vector<NRow>* nrows = nullptr;  // what the notification centre shows (stacks, singles)
    float sysVol = -1.f;        // Control Center: speakers 0..1 (-1 = none)
    bool sysMuted = false;
    int micMuted = -1;          // -1 no microphone, 0 live, 1 muted
    unsigned ctrlOn = 0;        // bit per tile: switched on
    int hotspot = 0;             // -1 = this PC cannot share its connection
    float brightness = -1.f;     // laptop screen 0..1 (-1: no controllable screen: the CPU / RAM strip shows instead)
    int battPct = -1;            // -1 = no battery
    bool battCharging = false;
    int powerMode = -1;          // 0 efficiency, 1 balanced, 2 better, 3 best (-1 unsupported)
    int cpuPct = 0, ramPct = 0;
    float ctrlPanelA = 0.f;     // 0 tiles .. 1 the "apps using memory" list
    const std::vector<CtrlApp>* ctrlApps = nullptr;
    int ctrlConfirm = -1;       // app row waiting for a second tap to close
    int ctrlHover = -1;         // 0..13 a tile, 100 slider, 101 speaker, 102 numbers, 200+ an app's Close
    int notifHover = -1;        // row under the cursor (its dismiss / quiet buttons show)
    int notifHoverPart = 0;     // 0 body, 1 dismiss, 2 quiet
    long long nowTime = 0;      // time(nullptr), for "2m ago"
    float notifScroll = 0.f;    // first visible row (fractional)
};

class Renderer {
public:
    float MeasureToast(const std::wstring& t);  // single-line width of a feedback message in the toast font; 0 before the renderer exists
    float MeasureIdleLyric(const std::wstring& t);  // single-line width of a lyric in the idle-pill font; 0 before the renderer exists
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
    void AccentGlow(float cx, float cy, float rx, float ry, const float* c, float alpha);
    void DrawTimerSlide(const Scene& s, float L, float w, float a);
    void DrawControlsSlide(const Scene& s, float L, float w, float a);
    void IdleLyricLine(const std::wstring& t, float x0, float x1, float h, float yOff, float a);
    void EnsureArt(const MediaInfo& m);
    void DrawVinyl(const MediaInfo& m, float cx, float cy, float R, float deg, float a, float swap = 1.f);
    void DrawArt(const MediaInfo& m, float x, float y, float size, float radius, float a);
    void DrawMusicSlide(const Scene& s, float L, float w, float a);
    void DrawClock(float x0, float x1, float y0, float y1, const std::wstring& cur, const std::wstring& prev, float roll, float a,
                   IDWriteTextFormat* font, float& digitW, float& colonW, float rollPx);
    float clockDigitW_ = 0.f, clockColonW_ = 0.f, bigDigitW_ = 0.f, bigColonW_ = 0.f;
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
    void DrawSliverGlow(const Scene& s, float x0, float w, float h, float r, float strength);  // light along the bottom edge of the thin browser pill
    void DrawNotifList(const Scene& s, float x0, float w, float h, float expAll);
    void DrawBannerText(const NotifLine& n, int mode, float w, float h, float alpha);
    void DrawAppIcon(const NotifLine& n, float cx, float cy, float size, float alpha);
    void DrawLauncher(const Scene& s, float x0, float w, float h);
    float TextW(IDWriteTextFormat* f, const wchar_t* t, UINT32 n);
    void PruneIcons(const std::vector<ShelfItem>& items);

    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;

    std::unordered_map<uint32_t, Ptr<ID2D1Bitmap1>> clipThumbs_;
    struct IconEntry { int px = 0; Ptr<ID2D1Bitmap1> bmp; };

    Ptr<ID3D11Device> d3d_;
    Ptr<IDXGISwapChain1> swap_;
    Ptr<ID2D1Factory1> d2dFactory_;
    Ptr<ID2D1RoundedRectangleGeometry> pillGeo_;  // the pill outline in pill-local coordinates (clips glows)
    Ptr<ID2D1Device> d2dDevice_;
    Ptr<ID2D1DeviceContext> dc_;
    Ptr<IDCompositionDesktopDevice> dcomp_;
    Ptr<IDCompositionTarget> target_;
    Ptr<IDCompositionVisual2> visual_;
    Ptr<IDCompositionEffectGroup> effect_;
    Ptr<IDWriteFactory> dw_;
    Ptr<IDWriteInlineObject> ellipsis_;
    Ptr<ID2D1SolidColorBrush> brush_;
    Ptr<ID2D1Bitmap1> artBmp_;
    Ptr<ID2D1BitmapBrush1> artBrush_;
    uint32_t artGen_ = 0xFFFFFFFFu;
    Ptr<ID2D1BitmapBrush1> oldArtBrush_;  // the label before the last track change
    int oldArtW_ = 0, artWCur_ = 0;
    Ptr<ID2D1Bitmap1> noise_;
    Ptr<ID2D1BitmapBrush1> noiseBrush_;
    Ptr<ID2D1RadialGradientBrush> glowBrush_;  // warm orange, centre -> clear
    Ptr<ID2D1LinearGradientBrush> fadeBrush_;  // fading previews at the edges of the halves and the shelf
    Ptr<ID2D1RadialGradientBrush> spotBrush_;  // white light that follows the cursor over the drop box
    Ptr<ID2D1StrokeStyle> dashStyle_[20];      // marching dashes, one style per offset step
    Ptr<IDWriteTextFormat> fLabel_, fClock_, fLyric_, fIdleL_, fIdleT_, fIdleA_, fMedT_, fTitle_, fSmall_, fRow_, fHdr_, fBtn_, fTile_;
    std::unordered_map<uint32_t, IconEntry> icons_;
    std::unordered_map<uint32_t, Ptr<ID2D1Bitmap1>> appIcons_;  // notification app logos by key
    Ptr<ID2D1PathGeometry> iconGeo_[kIconKinds];  // built on first use
    Ptr<ID2D1StrokeStyle> iconStroke_;

    float dpi_ = 96.f;
    float opacity_ = 1.f;
};

}  // namespace mydock
