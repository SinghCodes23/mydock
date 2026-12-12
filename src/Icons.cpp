#include "Icons.h"

#include <wrl/client.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace mydock {
namespace {

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------- path data (24x24 grid)
std::string F(float v) {
    char b[24];
    snprintf(b, sizeof b, "%g", (double)v);
    return b;
}
// Full circle as two arcs.
std::string Circle(float cx, float cy, float r) {
    return "M" + F(cx + r) + " " + F(cy) + "a" + F(r) + " " + F(r) + " 0 1 1 " + F(-2 * r) + " 0" + "a" + F(r) + " " + F(r) +
           " 0 1 1 " + F(2 * r) + " 0 ";
}
std::string RRect(float x, float y, float w, float h, float r) {
    return "M" + F(x + r) + " " + F(y) + "h" + F(w - 2 * r) + "a" + F(r) + " " + F(r) + " 0 0 1 " + F(r) + " " + F(r) + "v" +
           F(h - 2 * r) + "a" + F(r) + " " + F(r) + " 0 0 1 " + F(-r) + " " + F(r) + "h" + F(-(w - 2 * r)) + "a" + F(r) + " " +
           F(r) + " 0 0 1 " + F(-r) + " " + F(-r) + "v" + F(-(h - 2 * r)) + "a" + F(r) + " " + F(r) + " 0 0 1 " + F(r) + " " +
           F(-r) + "z ";
}

std::string IconData(IconKind k) {
    switch (k) {
        case IconKind::Music:
            return "M9 18V5l12-2v13 " + Circle(6, 18, 3) + Circle(18, 16, 3);
        case IconKind::Controls:
            return "M4 8h10 M18 8h2 M4 16h2 M10 16h10 " + Circle(16, 8, 2) + Circle(8, 16, 2);
        case IconKind::Clock:
            return Circle(12, 12, 9) + "M12 7v5l3 2";
        case IconKind::Clipboard:
            return RRect(8, 2.5f, 8, 4, 1.2f) +
                   "M16 4.5h1.5a2 2 0 0 1 2 2V19a2 2 0 0 1-2 2h-11a2 2 0 0 1-2-2V6.5a2 2 0 0 1 2-2H8 "
                   "M8.5 12h7 M8.5 16h5";
        case IconKind::Tray:
            return "M12 3v10 M8 9.5l4 4 4-4 M4 14v5a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-5";
        case IconKind::Magnifier:
            return Circle(11, 11, 7) + "M21 21l-4.3-4.3";
        case IconKind::Scissors:
            return Circle(6, 6, 3) + "M8.12 8.12 12 12 M20 4 8.12 15.88 " + Circle(6, 18, 3) + "M14.8 14.8 20 20";
        case IconKind::Zip:
            return "M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z M14 3v5h5 "
                   "M12 5.2v1.6 M12 9v1.6 M12 12.8v1.6 " +
                   Circle(12, 17.4f, 1.9f);
        case IconKind::Bell:
            return "M6 8a6 6 0 0 1 12 0c0 7 3 9 3 9H3s3-2 3-9 M10.3 21a1.9 1.9 0 0 0 3.4 0";
        case IconKind::Copy:
            return RRect(9, 9, 12, 12, 2) + "M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1";
        case IconKind::Clear:
            return "M3 6h18 M8 6V4a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v2 M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6 "
                   "M10 11v6 M14 11v6";
        case IconKind::Mic:
            return RRect(9, 2, 6, 11, 3) + "M5 11a7 7 0 0 0 14 0 M12 18v4 M8.5 22h7";
        case IconKind::Wifi:
            return "M2 9a15 15 0 0 1 20 0 M5.5 12.5a10 10 0 0 1 13 0 M9 16a5 5 0 0 1 6 0 M12 19.6v.4";
        case IconKind::Bluetooth:
            return "M6.5 7.5l11 9-5.5 4.5V3l5.5 4.5-11 9";
        case IconKind::Lock:
            return RRect(5, 11, 14, 10, 2) + "M8 11V7a4 4 0 0 1 8 0v4";
        case IconKind::Gear:
            return Circle(12, 12, 3.5f) + "M12 2.5v3 M12 18.5v3 M2.5 12h3 M18.5 12h3 M5.3 5.3l2.1 2.1 M16.6 16.6l2.1 2.1 M18.7 5.3l-2.1 2.1 M7.4 16.6l-2.1 2.1";
        case IconKind::Gamepad:
            return RRect(2, 7, 20, 11, 5) + "M7 10.5v4 M5 12.5h4 M15.5 11.6v.4 M18 13.6v.4";
        case IconKind::Cup:
            return "M4 9h13v5a5 5 0 0 1-5 5H9a5 5 0 0 1-5-5z M17 10h1.5a2.5 2.5 0 0 1 0 5H17 M8 3v2 M12 3v2";
        case IconKind::Headphones:
            return "M4 15v-3a8 8 0 0 1 16 0v3 " + RRect(3, 14, 4, 7, 1.5f) + RRect(17, 14, 4, 7, 1.5f);
        case IconKind::Bolt:
            return "M13 2 4 14h7l-1 8 9-12h-7z";
        case IconKind::Chip:
            return RRect(6, 6, 12, 12, 2) + "M9 2v4 M15 2v4 M9 18v4 M15 18v4 M2 9h4 M2 15h4 M18 9h4 M18 15h4";
        case IconKind::Airplane:
            return "M12 2.5L13.5 4V9L21 13.5V16L13.5 13.5V18.5L15.5 20V21.5L12 20.5L8.5 21.5V20L10.5 18.5V13.5L3 16V13.5L10.5 9V4Z";
        case IconKind::Hotspot:
            return "M10.5 12a1.5 1.5 0 1 0 3 0a1.5 1.5 0 1 0-3 0 M8.5 8.5a5 5 0 0 0 0 7 M15.5 8.5a5 5 0 0 1 0 7 M5.5 5.5a9 9 0 0 0 0 13 M18.5 5.5a9 9 0 0 1 0 13";
        case IconKind::Captions:
            return RRect(3, 5, 18, 14, 2) + "M7 15h4 M15 15h2 M7 11h2 M13 11h4";
        case IconKind::Cast:
            return "M3 8V6a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2h-6 M3 12a9 9 0 0 1 9 9 M3 16a5 5 0 0 1 5 5 M3 20h1";
        case IconKind::Project:
            return RRect(2, 4, 20, 13, 2) + "M8 21h8 M12 17v4";
        case IconKind::Moon:
            return "M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8z";
        case IconKind::Shelf:  // an open tray with a sheet standing in it: "files are held here"
            return "M3.5 12.5v6a2.5 2.5 0 0 0 2.5 2.5h12a2.5 2.5 0 0 0 2.5-2.5v-6 "
                   "M7 12.5V5a2 2 0 0 1 2-2h6a2 2 0 0 1 2 2v7.5 M10 8h4 M10 11h2.5";
        case IconKind::TrayBox:
            return "M4 14v5a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-5";
        case IconKind::ArrowDown:
            return "M12 3v10 M8 9.5l4 4 4-4";
        case IconKind::Pin:
            return "M12 16v5 M8 3h8 M9 3v7l-3 6h12l-3-6V3";
        case IconKind::Pause:
            return "M8 5v14 M16 5v14";
        case IconKind::Play:
            return "M8 5l11 7-11 7z";
        case IconKind::Shuffle:
            return "M16 3h5v5 M4 20L21 3 M21 16v5h-5 M15 15l6 6 M4 4l5 5";
        case IconKind::Repeat:
            return "M17 2l4 4-4 4 M3 11v-1a4 4 0 0 1 4-4h14 M7 22l-4-4 4-4 M21 13v1a4 4 0 0 1-4 4H3";
        case IconKind::Lyrics:
            return "M3 6h18 M3 11h12 M3 16h16 M3 21h9";
        case IconKind::Volume:
            return "M11 5L6 9H2v6h4l5 4V5z M15.5 8.5a5 5 0 0 1 0 7 M19 5a10 10 0 0 1 0 14";
        case IconKind::Hourglass:
            return "M6 3h12 M6 21h12 M7 3v3a5 5 0 0 0 2 4l3 2-3 2a5 5 0 0 0-2 4v3 M17 3v3a5 5 0 0 1-2 4l-3 2 3 2a5 5 0 0 1 2 4v3";
        case IconKind::Stopwatch:
            return Circle(12, 13.5f, 7.5f) + "M12 10v4l2.5 1.5 M10 2.5h4 M12 2.5v3.5 M18.6 7.4l1.4-1.4";
        case IconKind::VolumeMute:
            return "M11 5L6 9H2v6h4l5 4V5z M22 9l-6 6 M16 9l6 6";
        case IconKind::Prev:
            return "M7 5v14 M19 5l-10 7 10 7z";
        case IconKind::Next:
            return "M17 5v14 M5 5l10 7-10 7z";
        case IconKind::Battery:
            return RRect(2, 7, 17, 10, 2.5f) + "M21.5 10.5v3";
        case IconKind::BatteryBolt:
            return RRect(2, 7, 17, 10, 2.5f) + "M21.5 10.5v3 M11.5 9.5l-2.5 3.2h4.2l-2.5 3.2";
        case IconKind::Select:
            return RRect(3, 3, 18, 18, 4) + "M8 12.4l2.8 2.8L16.2 9.4";
        default:
            return {};
    }
}

// ---------------------------------------------------------------- tiny SVG path reader
bool SkipSep(const char*& p, const char* e) {
    while (p < e && (std::isspace((unsigned char)*p) || *p == ',')) ++p;
    return p < e;
}
bool Num(const char*& p, const char* e, float& v) {
    if (!SkipSep(p, e)) return false;
    char* end = nullptr;
    const double d = std::strtod(p, &end);
    if (end == p) return false;
    p = end;
    v = (float)d;
    return true;
}

}  // namespace

HRESULT BuildIconGeometry(ID2D1Factory1* factory, IconKind kind, ID2D1PathGeometry** out) {
    if (!factory || !out) return E_INVALIDARG;
    const std::string d = IconData(kind);
    if (d.empty()) return E_INVALIDARG;

    ComPtr<ID2D1PathGeometry> geo;
    HRESULT hr = factory->CreatePathGeometry(&geo);
    if (FAILED(hr)) return hr;
    ComPtr<ID2D1GeometrySink> sink;
    hr = geo->Open(&sink);
    if (FAILED(hr)) return hr;

    bool open = false;
    D2D1_POINT_2F cur{0, 0}, start{0, 0}, lastCtl{0, 0};
    char prevCmd = 0, cmd = 0;
    const char* p = d.c_str();
    const char* e = p + d.size();

    auto endFig = [&](bool close) {
        if (open) {
            sink->EndFigure(close ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
            open = false;
        }
    };
    auto beginAt = [&](D2D1_POINT_2F pt) {
        endFig(false);
        sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_HOLLOW);
        open = true;
        start = pt;
    };
    auto ensure = [&]() {
        if (!open) beginAt(cur);
    };

    bool ok = true;
    while (ok && SkipSep(p, e)) {
        if (std::isalpha((unsigned char)*p)) cmd = *p++;
        else if (!cmd) break;
        const bool rel = std::islower((unsigned char)cmd) != 0;
        const char C = (char)std::toupper((unsigned char)cmd);
        float a[7] = {};
        auto need = [&](int n) {
            for (int i = 0; i < n; ++i)
                if (!Num(p, e, a[i])) return false;
            return true;
        };
        const float ox = rel ? cur.x : 0.f, oy = rel ? cur.y : 0.f;

        switch (C) {
            case 'M': {
                if (!(ok = need(2))) break;
                cur = D2D1::Point2F(ox + a[0], oy + a[1]);
                beginAt(cur);
                cmd = rel ? 'l' : 'L';  // extra pairs after M are line-tos
                break;
            }
            case 'L': {
                if (!(ok = need(2))) break;
                ensure();
                cur = D2D1::Point2F(ox + a[0], oy + a[1]);
                sink->AddLine(cur);
                break;
            }
            case 'H': {
                if (!(ok = need(1))) break;
                ensure();
                cur.x = ox + a[0];
                sink->AddLine(cur);
                break;
            }
            case 'V': {
                if (!(ok = need(1))) break;
                ensure();
                cur.y = oy + a[0];
                sink->AddLine(cur);
                break;
            }
            case 'C': {
                if (!(ok = need(6))) break;
                ensure();
                const D2D1_POINT_2F c1 = D2D1::Point2F(ox + a[0], oy + a[1]);
                const D2D1_POINT_2F c2 = D2D1::Point2F(ox + a[2], oy + a[3]);
                const D2D1_POINT_2F pt = D2D1::Point2F(ox + a[4], oy + a[5]);
                sink->AddBezier(D2D1::BezierSegment(c1, c2, pt));
                lastCtl = c2;
                cur = pt;
                break;
            }
            case 'S': {
                if (!(ok = need(4))) break;
                ensure();
                const bool smooth = (prevCmd == 'C' || prevCmd == 'S');
                const D2D1_POINT_2F c1 = smooth ? D2D1::Point2F(2 * cur.x - lastCtl.x, 2 * cur.y - lastCtl.y) : cur;
                const D2D1_POINT_2F c2 = D2D1::Point2F(ox + a[0], oy + a[1]);
                const D2D1_POINT_2F pt = D2D1::Point2F(ox + a[2], oy + a[3]);
                sink->AddBezier(D2D1::BezierSegment(c1, c2, pt));
                lastCtl = c2;
                cur = pt;
                break;
            }
            case 'A': {
                if (!(ok = need(7))) break;
                ensure();
                const D2D1_POINT_2F pt = D2D1::Point2F(ox + a[5], oy + a[6]);
                if (a[0] <= 0.f || a[1] <= 0.f) {
                    sink->AddLine(pt);
                } else if (pt.x != cur.x || pt.y != cur.y) {
                    sink->AddArc(D2D1::ArcSegment(pt, D2D1::SizeF(a[0], a[1]), a[2],
                                                  a[4] > 0.5f ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                                  a[3] > 0.5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                }
                cur = pt;
                break;
            }
            case 'Z': {
                endFig(true);
                cur = start;
                cmd = 0;
                break;
            }
            default:
                ok = false;
                break;
        }
        prevCmd = C;
    }
    endFig(false);
    hr = sink->Close();
    if (FAILED(hr)) return hr;
    if (!ok) return E_FAIL;
    *out = geo.Detach();
    return S_OK;
}

bool IconForSlide(const std::wstring& id, IconKind& out) {
    if (id == L"music") out = IconKind::Music;
    else if (id == L"controls") out = IconKind::Controls;
    else if (id == L"launcher") out = IconKind::Magnifier;
    else if (id == L"clock") out = IconKind::Clock;
    else if (id == L"clipboard") out = IconKind::Shelf;  // the Files slide; the clipboard icon is the panel button
    else return false;
    return true;
}

D2D1_COLOR_F AccentForSlide(const std::wstring& id) {
    if (id == L"music") return D2D1::ColorF(1.00f, 0.36f, 0.54f);
    if (id == L"controls") return D2D1::ColorF(0.21f, 0.82f, 0.50f);
    if (id == L"launcher") return D2D1::ColorF(0.30f, 0.72f, 1.00f);
    if (id == L"clock") return D2D1::ColorF(1.00f, 0.62f, 0.26f);
    if (id == L"clipboard") return D2D1::ColorF(0.61f, 0.48f, 1.00f);
    return D2D1::ColorF(1.f, 1.f, 1.f);
}

}  // namespace mydock
