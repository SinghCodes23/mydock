#include "ui/NotchRenderer.hpp"

#include "core/Version.hpp"

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace mydock::linux_app {

namespace {

constexpr double kPi = 3.14159265358979323846;

void RoundedRect(cairo_t* cr, double x, double y, double w, double h, double r) {
    r = std::clamp(r, 0.0, std::min(w, h) * 0.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -kPi * 0.5, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, kPi * 0.5);
    cairo_arc(cr, x + r, y + h - r, r, kPi * 0.5, kPi);
    cairo_arc(cr, x + r, y + r, r, kPi, kPi * 1.5);
    cairo_close_path(cr);
}

enum class TextAlign { Left, Center, Right };

void DrawText(cairo_t* cr,
              const std::string& text,
              double x,
              double y,
              double w,
              double h,
              double sizePx,
              bool bold,
              double r,
              double g,
              double b,
              double a = 1.0,
              TextAlign align = TextAlign::Left,
              bool monospace = false,
              bool ellipsize = true) {
    if (text.empty() || w <= 2.0 || h <= 2.0) return;
    PangoLayout* layout = pango_cairo_create_layout(cr);
    pango_layout_set_text(layout, text.c_str(), static_cast<int>(text.size()));

    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, monospace ? "Monospace" : "Sans");
    pango_font_description_set_absolute_size(desc, sizePx * PANGO_SCALE);
    pango_font_description_set_weight(desc, bold ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_NORMAL);
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);

    if (ellipsize) {
        pango_layout_set_width(layout, static_cast<int>(w * PANGO_SCALE));
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
        pango_layout_set_single_paragraph_mode(layout, TRUE);
    }

    int tw = 0;
    int th = 0;
    pango_layout_get_pixel_size(layout, &tw, &th);
    double dx = x;
    if (align == TextAlign::Center) dx = x + (w - tw) * 0.5;
    else if (align == TextAlign::Right) dx = x + (w - tw);
    const double dy = y + (h - th) * 0.5;

    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, dx, dy);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

std::string FormatClock(bool use24h) {
    const std::time_t now = std::time(nullptr);
    struct tm lt{};
    localtime_r(&now, &lt);
    char buf[16];
    if (use24h) {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    } else {
        int h = lt.tm_hour % 12;
        if (h == 0) h = 12;
        std::snprintf(buf, sizeof(buf), "%d:%02d %s", h, lt.tm_min, lt.tm_hour >= 12 ? "PM" : "AM");
    }
    return buf;
}

std::string FormatDurationMs(int64_t ms) {
    if (ms < 0) ms = 0;
    const int64_t totalSec = ms / 1000;
    const int64_t m = totalSec / 60;
    const int64_t s = totalSec % 60;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%lld:%02lld", static_cast<long long>(m), static_cast<long long>(s));
    return buf;
}

std::string FormatBytes(uint64_t bytes) {
    char buf[32];
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.0f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

std::string RelativeTime(int64_t epochSec) {
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    const int64_t diff = std::max<int64_t>(0, now - epochSec);
    if (diff < 60) return "now";
    if (diff < 3600) return std::to_string(diff / 60) + "m";
    return std::to_string(diff / 3600) + "h";
}

void DrawPlayIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a = 1.0) {
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, cx - sz * 0.35, cy - sz * 0.48);
    cairo_line_to(cr, cx + sz * 0.50, cy);
    cairo_line_to(cr, cx - sz * 0.35, cy + sz * 0.48);
    cairo_close_path(cr);
    cairo_fill(cr);
}

void DrawPauseIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a = 1.0) {
    cairo_set_source_rgba(cr, r, g, b, a);
    const double bw = sz * 0.25;
    const double bh = sz * 0.86;
    RoundedRect(cr, cx - sz * 0.36, cy - bh * 0.5, bw, bh, 1.5);
    cairo_fill(cr);
    RoundedRect(cr, cx + sz * 0.11, cy - bh * 0.5, bw, bh, 1.5);
    cairo_fill(cr);
}

void DrawSkipIcon(cairo_t* cr, double cx, double cy, double sz, bool next, double r, double g, double b, double a = 1.0) {
    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    if (!next) cairo_scale(cr, -1.0, 1.0);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, -sz * 0.45, -sz * 0.40);
    cairo_line_to(cr, sz * 0.20, 0.0);
    cairo_line_to(cr, -sz * 0.45, sz * 0.40);
    cairo_close_path(cr);
    cairo_fill(cr);
    RoundedRect(cr, sz * 0.24, -sz * 0.40, sz * 0.18, sz * 0.80, 1.0);
    cairo_fill(cr);
    cairo_restore(cr);
}

void DrawShuffleIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.5);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, cx - sz * 0.5, cy - sz * 0.28);
    cairo_curve_to(cr, cx - sz * 0.1, cy - sz * 0.28, cx + sz * 0.1, cy + sz * 0.28, cx + sz * 0.5, cy + sz * 0.28);
    cairo_stroke(cr);
    cairo_move_to(cr, cx - sz * 0.5, cy + sz * 0.28);
    cairo_curve_to(cr, cx - sz * 0.1, cy + sz * 0.28, cx + sz * 0.1, cy - sz * 0.28, cx + sz * 0.5, cy - sz * 0.28);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void DrawLoopIcon(cairo_t* cr, double cx, double cy, double sz, bool single, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.5);
    RoundedRect(cr, cx - sz * 0.5, cy - sz * 0.32, sz, sz * 0.64, sz * 0.22);
    cairo_stroke(cr);
    if (single) {
        DrawText(cr, "1", cx - 5, cy - 6, 10, 12, 8.0, true, r, g, b, a, TextAlign::Center, false, false);
    }
    cairo_restore(cr);
}

void DrawBellIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.4);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy - sz * 0.08, sz * 0.30, kPi, 0.0);
    cairo_line_to(cr, cx + sz * 0.40, cy + sz * 0.28);
    cairo_line_to(cr, cx - sz * 0.40, cy + sz * 0.28);
    cairo_close_path(cr);
    cairo_stroke(cr);
    cairo_arc(cr, cx, cy + sz * 0.38, sz * 0.10, 0.0, kPi);
    cairo_fill(cr);
    cairo_restore(cr);
}

void DrawGearIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.5);
    cairo_arc(cr, cx, cy, sz * 0.28, 0.0, 2.0 * kPi);
    cairo_stroke(cr);
    for (int i = 0; i < 6; ++i) {
        const double ang = i * (kPi / 3.0);
        cairo_move_to(cr, cx + std::cos(ang) * sz * 0.34, cy + std::sin(ang) * sz * 0.34);
        cairo_line_to(cr, cx + std::cos(ang) * sz * 0.48, cy + std::sin(ang) * sz * 0.48);
    }
    cairo_stroke(cr);
    cairo_restore(cr);
}

void DrawMoonIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_arc(cr, cx, cy, sz * 0.36, 0.4, 2.0 * kPi - 0.8);
    cairo_arc_negative(cr, cx + sz * 0.18, cy - sz * 0.12, sz * 0.28, 2.0 * kPi - 0.6, 0.5);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_restore(cr);
}

void DrawSpeakerIcon(cairo_t* cr, double cx, double cy, double sz, bool muted, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, cx - sz * 0.45, cy - sz * 0.18);
    cairo_line_to(cr, cx - sz * 0.20, cy - sz * 0.18);
    cairo_line_to(cr, cx + sz * 0.08, cy - sz * 0.42);
    cairo_line_to(cr, cx + sz * 0.08, cy + sz * 0.42);
    cairo_line_to(cr, cx - sz * 0.20, cy + sz * 0.18);
    cairo_line_to(cr, cx - sz * 0.45, cy + sz * 0.18);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_set_line_width(cr, 1.4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    if (muted) {
        cairo_move_to(cr, cx + sz * 0.22, cy - sz * 0.20);
        cairo_line_to(cr, cx + sz * 0.48, cy + sz * 0.20);
        cairo_move_to(cr, cx + sz * 0.48, cy - sz * 0.20);
        cairo_line_to(cr, cx + sz * 0.22, cy + sz * 0.20);
        cairo_stroke(cr);
    } else {
        cairo_arc(cr, cx + sz * 0.14, cy, sz * 0.22, -0.7, 0.7);
        cairo_stroke(cr);
        cairo_arc(cr, cx + sz * 0.14, cy, sz * 0.36, -0.7, 0.7);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

void DrawMicIcon(cairo_t* cr, double cx, double cy, double sz, bool muted, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    RoundedRect(cr, cx - sz * 0.16, cy - sz * 0.44, sz * 0.32, sz * 0.54, sz * 0.16);
    cairo_fill(cr);
    cairo_set_line_width(cr, 1.4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_arc(cr, cx, cy - sz * 0.04, sz * 0.30, 0.0, kPi);
    cairo_stroke(cr);
    cairo_move_to(cr, cx, cy + sz * 0.26);
    cairo_line_to(cr, cx, cy + sz * 0.44);
    cairo_stroke(cr);
    if (muted) {
        cairo_set_source_rgba(cr, 0.95, 0.32, 0.30, a);
        cairo_move_to(cr, cx - sz * 0.38, cy - sz * 0.38);
        cairo_line_to(cr, cx + sz * 0.38, cy + sz * 0.38);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

void DrawSunIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_arc(cr, cx, cy, sz * 0.22, 0.0, 2.0 * kPi);
    cairo_fill(cr);
    cairo_set_line_width(cr, 1.4);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    for (int i = 0; i < 8; ++i) {
        const double ang = i * (kPi * 0.25);
        cairo_move_to(cr, cx + std::cos(ang) * sz * 0.32, cy + std::sin(ang) * sz * 0.32);
        cairo_line_to(cr, cx + std::cos(ang) * sz * 0.46, cy + std::sin(ang) * sz * 0.46);
    }
    cairo_stroke(cr);
    cairo_restore(cr);
}

void DrawWifiIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.5);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    const double oy = cy + sz * 0.26;
    cairo_arc(cr, cx, oy, sz * 0.24, -kPi * 0.78, -kPi * 0.22);
    cairo_stroke(cr);
    cairo_arc(cr, cx, oy, sz * 0.44, -kPi * 0.78, -kPi * 0.22);
    cairo_stroke(cr);
    cairo_arc(cr, cx, oy, sz * 0.07, 0.0, 2.0 * kPi);
    cairo_fill(cr);
    cairo_restore(cr);
}

void DrawBtIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.4);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_move_to(cr, cx - sz * 0.22, cy - sz * 0.22);
    cairo_line_to(cr, cx + sz * 0.22, cy + sz * 0.20);
    cairo_line_to(cr, cx, cy + sz * 0.42);
    cairo_line_to(cr, cx, cy - sz * 0.42);
    cairo_line_to(cr, cx + sz * 0.22, cy - sz * 0.20);
    cairo_line_to(cr, cx - sz * 0.22, cy + sz * 0.22);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void DrawLockIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.4);
    cairo_arc(cr, cx, cy - sz * 0.14, sz * 0.20, kPi, 0.0);
    cairo_stroke(cr);
    RoundedRect(cr, cx - sz * 0.30, cy - sz * 0.12, sz * 0.60, sz * 0.50, 2.5);
    cairo_fill(cr);
    cairo_restore(cr);
}

void DrawSearchIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.7);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_arc(cr, cx - sz * 0.08, cy - sz * 0.08, sz * 0.28, 0.0, 2.0 * kPi);
    cairo_stroke(cr);
    cairo_move_to(cr, cx + sz * 0.14, cy + sz * 0.14);
    cairo_line_to(cr, cx + sz * 0.38, cy + sz * 0.38);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void DrawLyricsIcon(cairo_t* cr, double cx, double cy, double sz, double r, double g, double b, double a) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_set_line_width(cr, 1.5);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, cx - sz * 0.34, cy - sz * 0.24);
    cairo_line_to(cr, cx + sz * 0.34, cy - sz * 0.24);
    cairo_move_to(cr, cx - sz * 0.34, cy);
    cairo_line_to(cr, cx + sz * 0.20, cy);
    cairo_move_to(cr, cx - sz * 0.34, cy + sz * 0.24);
    cairo_line_to(cr, cx + sz * 0.30, cy + sz * 0.24);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void DrawEqualizer(cairo_t* cr, double x, double cy, double t, double r, double g, double b) {
    cairo_set_source_rgba(cr, r, g, b, 0.95);
    for (int i = 0; i < 3; ++i) {
        const double phase = t * (4.6 + i * 1.1) + i * 1.9;
        const double h = 4.0 + (std::sin(phase) * 0.5 + 0.5) * 9.0;
        RoundedRect(cr, x + i * 4.2, cy - h * 0.5, 2.6, h, 1.3);
        cairo_fill(cr);
    }
}

void DrawAlbumArt(cairo_t* cr,
                  double x,
                  double y,
                  double sz,
                  double radius,
                  const NotchViewState& st) {
    cairo_save(cr);
    RoundedRect(cr, x, y, sz, sz, radius);
    cairo_clip(cr);

    if (st.albumArt) {
        const int iw = cairo_image_surface_get_width(st.albumArt);
        const int ih = cairo_image_surface_get_height(st.albumArt);
        if (iw > 0 && ih > 0) {
            const double scale = std::max(sz / iw, sz / ih);
            const double ox = x + (sz - iw * scale) * 0.5;
            const double oy = y + (sz - ih * scale) * 0.5;
            cairo_translate(cr, ox, oy);
            cairo_scale(cr, scale, scale);
            cairo_set_source_surface(cr, st.albumArt, 0.0, 0.0);
            cairo_paint(cr);
            cairo_restore(cr);
            return;
        }
    }

    // Minimal rotating vinyl fallback
    cairo_pattern_t* bg = cairo_pattern_create_linear(x, y, x + sz, y + sz);
    cairo_pattern_add_color_stop_rgb(bg, 0.0, 0.14, 0.14, 0.16);
    cairo_pattern_add_color_stop_rgb(bg, 1.0, 0.07, 0.07, 0.08);
    cairo_set_source(cr, bg);
    cairo_paint(cr);
    cairo_pattern_destroy(bg);

    const double cx = x + sz * 0.5;
    const double cy = y + sz * 0.5;
    cairo_translate(cr, cx, cy);
    if (st.media.playing) {
        cairo_rotate(cr, st.animTimeSec * 0.9);
    }
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
    cairo_set_line_width(cr, 1.0);
    cairo_arc(cr, 0, 0, sz * 0.36, 0, 2.0 * kPi);
    cairo_stroke(cr);
    cairo_arc(cr, 0, 0, sz * 0.25, 0, 2.0 * kPi);
    cairo_stroke(cr);
    cairo_set_source_rgba(cr, st.artColorValid ? st.artR : 0.9, st.artColorValid ? st.artG : 0.35, st.artColorValid ? st.artB : 0.3, 0.9);
    cairo_arc(cr, 0, 0, sz * 0.14, 0, 2.0 * kPi);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.05, 0.05, 0.06);
    cairo_arc(cr, 0, 0, sz * 0.05, 0, 2.0 * kPi);
    cairo_fill(cr);
    cairo_restore(cr);
}

void DrawSlider(cairo_t* cr, double x, double y, double w, double h, double frac, double r, double g, double b) {
    frac = std::clamp(frac, 0.0, 1.0);
    const double trackH = 5.0;
    const double ty = y + (h - trackH) * 0.5;
    RoundedRect(cr, x, ty, w, trackH, trackH * 0.5);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.14);
    cairo_fill(cr);

    if (frac > 0.001) {
        RoundedRect(cr, x, ty, std::max(trackH, w * frac), trackH, trackH * 0.5);
        cairo_set_source_rgba(cr, r, g, b, 0.95);
        cairo_fill(cr);
    }
    const double kx = x + w * frac;
    cairo_set_source_rgba(cr, 0.98, 0.98, 0.99, 1.0);
    cairo_arc(cr, kx, y + h * 0.5, 5.5, 0.0, 2.0 * kPi);
    cairo_fill(cr);
}

std::string SlideLabel(const std::string& id) {
    if (id == "clipboard") return "Files";
    if (id == "music") return "Music";
    if (id == "clock") return "Clock";
    if (id == "controls") return "Controls";
    return id;
}

}  // namespace

void NotchRenderer::AddHit(double x, double y, double w, double h, HitId id, uint32_t data) {
    hits_.push_back(HitRect{x, y, w, h, id, data});
}

const HitRect* NotchRenderer::HitTest(double x, double y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (it->Contains(x, y)) {
            return &(*it);
        }
    }
    return nullptr;
}

const HitRect* NotchRenderer::FindHit(HitId id, uint32_t data) const {
    for (const auto& h : hits_) {
        if (h.id == id && (data == 0 || h.data == data)) {
            return &h;
        }
    }
    return nullptr;
}

void NotchRenderer::DrawNotchShape(cairo_t* cr, const NotchBounds& b, double radius, bool anchoredTop) {
    const double r = std::clamp(radius, 4.0, std::min(b.w, b.h) * 0.5);
    if (!anchoredTop) {
        RoundedRect(cr, b.x, b.y, b.w, b.h, r);
        return;
    }
    // Top-attached Dynamic Island notch with subtle concave outer ears.
    const double ear = std::clamp(r * 0.45, 5.0, 12.0);
    cairo_new_path(cr);
    cairo_move_to(cr, b.x - ear, b.y);
    cairo_curve_to(cr, b.x - ear * 0.2, b.y, b.x, b.y + ear * 0.2, b.x, b.y + ear);
    cairo_line_to(cr, b.x, b.y + b.h - r);
    cairo_arc_negative(cr, b.x + r, b.y + b.h - r, r, kPi, kPi * 0.5);
    cairo_line_to(cr, b.x + b.w - r, b.y + b.h);
    cairo_arc_negative(cr, b.x + b.w - r, b.y + b.h - r, r, kPi * 0.5, 0.0);
    cairo_line_to(cr, b.x + b.w, b.y + ear);
    cairo_curve_to(cr, b.x + b.w, b.y + ear * 0.2, b.x + b.w + ear * 0.2, b.y, b.x + b.w + ear, b.y);
    cairo_close_path(cr);
}

NotchBounds NotchRenderer::Draw(cairo_t* cr, const NotchViewState& st) {
    hits_.clear();

    // Clear transparent canvas
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    NotchBounds b;
    b.w = std::clamp(st.notchW, 120.0, st.canvasW - 28.0);
    b.h = std::clamp(st.notchH, 28.0, st.canvasH - 12.0);
    b.x = (st.canvasW - b.w) * 0.5;
    b.y = st.anchoredTop ? 0.0 : 8.0;

    const double radius = 16.0 + st.expand * 10.0;
    const double alpha = st.dimmed ? 0.62 : 1.0;

    cairo_save(cr);

    // Subtle outer drop shadow for floating mode or expanded panel
    if (!st.anchoredTop || st.expand > 0.05) {
        DrawNotchShape(cr, {b.x, b.y + 3.0, b.w, b.h}, radius, st.anchoredTop);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.28 * alpha);
        cairo_fill(cr);
    }

    // Matte black notch body
    DrawNotchShape(cr, b, radius, st.anchoredTop);
    cairo_set_source_rgba(cr, 0.043, 0.043, 0.047, 0.98 * alpha);
    cairo_fill_preserve(cr);

    // Clip interior for subtle ambient glow and content
    cairo_save(cr);
    cairo_clip(cr);

    if ((st.theme == "albumTint" || st.media.playing) && st.media.active) {
        const double gr = st.artColorValid ? st.artR : 0.35;
        const double gg = st.artColorValid ? st.artG : 0.45;
        const double gb = st.artColorValid ? st.artB : 0.80;
        const double strength = (st.theme == "albumTint" ? 0.26 : 0.12) * alpha;
        cairo_pattern_t* glow = cairo_pattern_create_radial(
            b.x + b.w * 0.22, b.y + b.h * 0.35, 8.0,
            b.x + b.w * 0.22, b.y + b.h * 0.35, b.w * 0.65);
        cairo_pattern_add_color_stop_rgba(glow, 0.0, gr, gg, gb, strength);
        cairo_pattern_add_color_stop_rgba(glow, 1.0, gr, gg, gb, 0.0);
        cairo_set_source(cr, glow);
        cairo_paint(cr);
        cairo_pattern_destroy(glow);
    }

    if (st.isDragHover) {
        cairo_set_source_rgba(cr, 0.40, 0.72, 1.0, 0.12);
        cairo_paint(cr);
    }

    if (st.expand < 0.25) {
        AddHit(b.x, b.y, b.w, b.h, HitId::Pill);
        DrawCollapsedPill(cr, b, st);
    } else {
        cairo_push_group(cr);
        if (st.launcherOpen) {
            DrawLauncherOverlay(cr, b, st);
        } else if (st.notifOpen) {
            DrawNotifDrawer(cr, b, st);
        } else {
            DrawTopBar(cr, b, st);
            const double cx = b.x + 18.0;
            const double cy = b.y + 38.0;
            const double cw = b.w - 36.0;
            const double ch = b.h - 50.0;

            if (!st.slides.empty()) {
                cairo_save(cr);
                cairo_rectangle(cr, b.x + 6.0, cy - 2.0, b.w - 12.0, ch + 8.0);
                cairo_clip(cr);

                const int count = static_cast<int>(st.slides.size());
                const double basePos = st.slidePos;
                for (int i = 0; i < count; ++i) {
                    const double offset = (i - basePos) * (b.w - 12.0);
                    if (std::abs(offset) > b.w) continue;
                    const std::string& id = st.slides[i];
                    if (id == "music") DrawMusicSlide(cr, cx + offset, cy, cw, ch, st);
                    else if (id == "clock") DrawClockSlide(cr, cx + offset, cy, cw, ch, st);
                    else if (id == "clipboard") DrawClipboardSlide(cr, cx + offset, cy, cw, ch, st);
                    else if (id == "controls") DrawControlsSlide(cr, cx + offset, cy, cw, ch, st);
                }
                cairo_restore(cr);
            }
        }
        cairo_pop_group_to_source(cr);
        const double contentAlpha = std::clamp((st.expand - 0.20) / 0.55, 0.0, 1.0);
        cairo_paint_with_alpha(cr, contentAlpha * alpha);
    }

    // Transient bottom toast inside expanded notch
    if (!st.statusToast.empty() && st.expand > 0.4) {
        const double tw = std::min(b.w - 60.0, 260.0);
        const double tx = b.x + (b.w - tw) * 0.5;
        const double ty = b.y + b.h - 26.0;
        RoundedRect(cr, tx, ty, tw, 20.0, 10.0);
        cairo_set_source_rgba(cr, 0.96, 0.96, 0.97, 0.92);
        cairo_fill(cr);
        DrawText(cr, st.statusToast, tx + 8.0, ty, tw - 16.0, 20.0, 10.5, true,
                 0.06, 0.06, 0.07, 1.0, TextAlign::Center);
    }

    cairo_restore(cr);  // end interior clip

    // Crisp rim highlight
    DrawNotchShape(cr, b, radius, st.anchoredTop);
    if (st.isDragHover) {
        cairo_set_source_rgba(cr, 0.48, 0.78, 1.0, 0.85);
        cairo_set_line_width(cr, 1.5);
    } else if (st.timer.alertActive) {
        const double pulse = 0.45 + 0.50 * (std::sin(st.animTimeSec * 8.0) * 0.5 + 0.5);
        cairo_set_source_rgba(cr, 1.0, 0.35, 0.30, pulse);
        cairo_set_line_width(cr, 1.6);
    } else {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.11 * alpha);
        cairo_set_line_width(cr, 1.0);
    }
    cairo_stroke(cr);

    cairo_restore(cr);
    return b;
}

void NotchRenderer::DrawCollapsedPill(cairo_t* cr, const NotchBounds& b, const NotchViewState& st) {
    const double cy = b.y + b.h * 0.5;

    // Priority 1: Finished-timer alert (highest priority per docs/PRIORITY.md)
    if (st.timer.alertActive) {
        DrawText(cr, "Timer done  ·  " + st.timer.formatted, b.x + 16.0, b.y, b.w - 32.0, b.h,
                 12.0, true, 1.0, 0.48, 0.44, 1.0, TextAlign::Center, true);
        return;
    }

    // Priority 2: Transient status toast
    if (!st.statusToast.empty()) {
        DrawText(cr, st.statusToast, b.x + 16.0, b.y, b.w - 32.0, b.h,
                 12.0, true, 0.96, 0.96, 0.98, 1.0, TextAlign::Center);
        return;
    }

    // Priority 3: Active notification banner (respects Do Not Disturb and Focus work quiet mode)
    if (st.activeBanner && !st.dnd && !st.focusQuiet) {
        const NotifItem& n = *st.activeBanner;
        DrawBellIcon(cr, b.x + 20.0, cy, 13.0, 0.98, 0.80, 0.28, 1.0);
        std::string line;
        if (st.notifPreview == 2) {
            line = n.appName;
        } else if (st.notifPreview == 1) {
            line = n.appName + "  ·  " + n.summary;
        } else {
            line = n.summary.empty() ? n.appName : n.summary;
            if (!n.body.empty()) line += " — " + n.body;
        }
        DrawText(cr, line, b.x + 36.0, b.y, b.w - 64.0, b.h, 12.0, true, 0.96, 0.96, 0.97, 1.0);
        AddHit(b.x + b.w - 28.0, b.y, 24.0, b.h, HitId::NotifCloseBanner);
        DrawText(cr, "×", b.x + b.w - 26.0, b.y, 20.0, b.h, 13.0, false, 0.70, 0.70, 0.74, 1.0, TextAlign::Center);
        return;
    }

    double leftX = b.x + 14.0;
    double rightX = b.x + b.w - 14.0;

    // Left slot: Album art + playing music indicator, or mic mute dot
    if (st.media.playing) {
        DrawAlbumArt(cr, leftX, cy - 10.0, 20.0, 5.0, st);
        leftX += 26.0;
        DrawEqualizer(cr, rightX - 13.0, cy, st.animTimeSec,
                      st.artColorValid ? st.artR : 0.92,
                      st.artColorValid ? st.artG : 0.92,
                      st.artColorValid ? st.artB : 0.96);
        rightX -= 20.0;
    } else if (st.audio.micMuted) {
        cairo_set_source_rgba(cr, 0.95, 0.30, 0.28, 0.95);
        cairo_arc(cr, leftX + 4.0, cy, 3.8, 0.0, 2.0 * kPi);
        cairo_fill(cr);
        leftX += 14.0;
    }

    // Right slot: unread bell dot or update dot
    if (st.unreadCount > 0) {
        cairo_set_source_rgba(cr, 0.98, 0.76, 0.24, 0.95);
        cairo_arc(cr, rightX - 4.0, cy, 3.5, 0.0, 2.0 * kPi);
        cairo_fill(cr);
        rightX -= 12.0;
    } else if (st.updateAvailable) {
        cairo_set_source_rgba(cr, 0.38, 0.78, 1.0, 0.95);
        cairo_arc(cr, rightX - 4.0, cy, 3.5, 0.0, 2.0 * kPi);
        cairo_fill(cr);
        rightX -= 12.0;
    }

    // Center slot: active timer, active lyric snippet, clock, or "mydock"
    if (st.showTimerOnMinimizedDock && (st.timer.running || st.timer.overtimeMs > 0)) {
        const double ringX = leftX + 9.0;
        cairo_set_line_width(cr, 2.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.16);
        cairo_arc(cr, ringX, cy, 7.0, 0.0, 2.0 * kPi);
        cairo_stroke(cr);
        cairo_set_source_rgba(cr, 0.98, 0.65, 0.22, 0.95);
        cairo_arc(cr, ringX, cy, 7.0, -kPi * 0.5, -kPi * 0.5 + std::clamp(st.timer.progress, 0.0f, 1.0f) * 2.0 * kPi);
        cairo_stroke(cr);
        DrawText(cr, st.timer.formatted, ringX + 12.0, b.y, rightX - (ringX + 12.0), b.h,
                 12.0, true, 0.96, 0.96, 0.98, 1.0, TextAlign::Center, true);
        return;
    }

    if (st.media.playing && st.showLyricsOnMinimizedDock && !st.lyrics.empty() && st.lyricsSynced) {
        const int64_t posMs = st.media.InterpolatedPositionMs(st.nowMonoUs);
        const int idx = ActiveLyricIndex(st.lyrics, posMs);
        if (idx >= 0 && idx < static_cast<int>(st.lyrics.size()) && !st.lyrics[idx].text.empty()) {
            DrawText(cr, st.lyrics[idx].text, leftX, b.y, rightX - leftX, b.h,
                     11.5, false, 0.92, 0.92, 0.95, 0.96, TextAlign::Center);
            return;
        }
    }

    if (st.media.playing && !st.media.title.empty()) {
        DrawText(cr, st.media.title, leftX, b.y, rightX - leftX, b.h,
                 12.0, true, 0.95, 0.95, 0.97, 0.96, TextAlign::Center);
        return;
    }

    const std::string text = st.idleClock ? FormatClock(st.clock24h) : std::string("mydock");
    DrawText(cr, text, leftX, b.y, rightX - leftX, b.h,
             12.5, true, 0.92, 0.92, 0.94, 0.92, TextAlign::Center, st.idleClock);
}

void NotchRenderer::DrawTopBar(cairo_t* cr, const NotchBounds& b, const NotchViewState& st) {
    const double y = b.y + 8.0;
    const double h = 24.0;

    // Slide tabs (left)
    double tx = b.x + 18.0;
    for (size_t i = 0; i < st.slides.size(); ++i) {
        const bool active = static_cast<int>(i) == st.activeSlideIdx;
        const bool hovered = (st.hoverHitId == HitId::SlideDot && st.hoverHitData == static_cast<uint32_t>(i));
        const std::string label = SlideLabel(st.slides[i]);
        const double tw = std::max(54.0, 22.0 + static_cast<double>(label.size()) * 6.5);
        RoundedRect(cr, tx, y, tw, h, 12.0);
        if (active) {
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.16);
            cairo_fill(cr);
        } else if (hovered) {
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
            cairo_fill(cr);
        }
        DrawText(cr, label, tx, y, tw, h, 11.5, active,
                 active ? 0.98 : 0.62, active ? 0.98 : 0.62, active ? 0.99 : 0.66, 1.0,
                 TextAlign::Center, false, false);
        AddHit(tx, y, tw, h, HitId::SlideDot, static_cast<uint32_t>(i));
        tx += tw + 4.0;
    }

    // Right actions: update pill (if newer), DND, Bell, Settings
    double rx = b.x + b.w - 16.0;

    // Settings gear
    rx -= 24.0;
    if (st.hoverHitId == HitId::SettingsBtn) {
        RoundedRect(cr, rx, y, 24.0, h, 12.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
        cairo_fill(cr);
    }
    DrawGearIcon(cr, rx + 12.0, y + h * 0.5, 13.0, 0.78, 0.78, 0.82, 1.0);
    AddHit(rx, y, 24.0, h, HitId::SettingsBtn);

    // Bell button
    rx -= 28.0;
    if (st.hoverHitId == HitId::NotifBell) {
        RoundedRect(cr, rx, y, 24.0, h, 12.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
        cairo_fill(cr);
    }
    DrawBellIcon(cr, rx + 12.0, y + h * 0.5, 13.0, 0.85, 0.85, 0.88, 1.0);
    if (st.unreadCount > 0) {
        cairo_set_source_rgba(cr, 0.98, 0.72, 0.22, 1.0);
        cairo_arc(cr, rx + 18.0, y + 6.0, 3.2, 0.0, 2.0 * kPi);
        cairo_fill(cr);
    }
    AddHit(rx, y, 24.0, h, HitId::NotifBell);

    // DND moon button
    rx -= 28.0;
    if (st.dnd || st.hoverHitId == HitId::DndToggle) {
        RoundedRect(cr, rx, y, 24.0, h, 12.0);
        cairo_set_source_rgba(cr, st.dnd ? 0.55 : 1.0, st.dnd ? 0.45 : 1.0, st.dnd ? 0.98 : 1.0, st.dnd ? 0.25 : 0.10);
        cairo_fill(cr);
    }
    DrawMoonIcon(cr, rx + 12.0, y + h * 0.5, 13.0,
                 st.dnd ? 0.78 : 0.72, st.dnd ? 0.68 : 0.72, st.dnd ? 1.0 : 0.76, 1.0);
    AddHit(rx, y, 24.0, h, HitId::DndToggle);

    // Update badge pill
    if (st.updateAvailable && !st.updateTag.empty()) {
        const std::string ut = "Update " + st.updateTag;
        const double uw = 92.0;
        rx -= (uw + 8.0);
        RoundedRect(cr, rx, y + 1.0, uw, h - 2.0, 11.0);
        cairo_set_source_rgba(cr, 0.22, 0.62, 0.98, 0.24);
        cairo_fill(cr);
        DrawText(cr, ut, rx + 6.0, y, uw - 12.0, h, 10.5, true, 0.62, 0.86, 1.0, 1.0, TextAlign::Center);
        AddHit(rx, y, uw, h, HitId::UpdatePill);
    }
}

void NotchRenderer::DrawMusicSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st) {
    if (!st.media.active) {
        RoundedRect(cr, x + 2.0, y + 12.0, 86.0, 86.0, 18.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.06);
        cairo_fill(cr);
        DrawEqualizer(cr, x + 38.0, y + 55.0, 0.0, 0.45, 0.45, 0.48);
        DrawText(cr, "Nothing playing", x + 108.0, y + 26.0, w - 120.0, 26.0, 16.0, true, 0.90, 0.90, 0.92);
        DrawText(cr, "Start Spotify, Firefox, VLC, or any MPRIS player.", x + 108.0, y + 54.0, w - 120.0, 24.0,
                 12.0, false, 0.56, 0.56, 0.60);
        return;
    }

    const double artSz = st.showLyricsPanel ? 78.0 : 96.0;
    const double artY = y + 10.0;
    DrawAlbumArt(cr, x + 2.0, artY, artSz, 16.0, st);
    AddHit(x + 2.0, artY, artSz, artSz, HitId::RaisePlayer);

    const double infoX = x + artSz + 20.0;
    const double infoW = w - artSz - 24.0;

    // Player badge (clickable to cycle when multiple MPRIS players exist)
    if (!st.media.playerName.empty()) {
        const bool multi = st.mediaSources.size() > 1;
        const std::string badge = multi
                                      ? (st.media.playerName + " \xE2\x96\xB8 " + std::to_string(st.mediaSources.size()))
                                      : st.media.playerName;
        const double badgeW = multi
                                  ? std::min(infoW - 40.0, std::max(72.0, 22.0 + static_cast<double>(badge.size()) * 6.5))
                                  : (infoW - 36.0);
        if (multi && st.hoverHitId == HitId::CyclePlayer) {
            RoundedRect(cr, infoX - 6.0, artY - 1.0, badgeW + 12.0, 18.0, 9.0);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
            cairo_fill(cr);
        }
        DrawText(cr, badge, infoX, artY, badgeW, 16.0, 10.5, true,
                 st.artColorValid ? st.artR : 0.62,
                 st.artColorValid ? st.artG : 0.72,
                 st.artColorValid ? st.artB : 0.95, 0.95);
        if (multi) {
            AddHit(infoX - 6.0, artY - 2.0, badgeW + 12.0, 20.0, HitId::CyclePlayer);
        }
    }

    // Lyrics toggle button (top right of music slide)
    const double lyrX = x + w - 30.0;
    RoundedRect(cr, lyrX, artY - 2.0, 28.0, 24.0, 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, st.showLyricsPanel ? 0.22 : (st.hoverHitId == HitId::LyricsToggle ? 0.12 : 0.06));
    cairo_fill(cr);
    DrawLyricsIcon(cr, lyrX + 14.0, artY + 10.0, 13.0,
                   st.showLyricsPanel ? 1.0 : 0.70, st.showLyricsPanel ? 1.0 : 0.70, st.showLyricsPanel ? 1.0 : 0.74, 1.0);
    AddHit(lyrX, artY - 2.0, 28.0, 24.0, HitId::LyricsToggle);

    DrawText(cr, st.media.title.empty() ? "Unknown title" : st.media.title,
             infoX, artY + 16.0, infoW - 36.0, 24.0, 16.0, true, 0.97, 0.97, 0.98);
    std::string sub = st.media.artist;
    if (!st.media.album.empty()) {
        if (!sub.empty()) sub += "  ·  ";
        sub += st.media.album;
    }
    DrawText(cr, sub.empty() ? "Unknown artist" : sub,
             infoX, artY + 40.0, infoW - 8.0, 20.0, 12.0, false, 0.62, 0.62, 0.66);

    // Seek bar
    const int64_t posMs = st.media.InterpolatedPositionMs(st.nowMonoUs);
    const double frac = st.media.durationMs > 0
                            ? std::clamp(static_cast<double>(posMs) / static_cast<double>(st.media.durationMs), 0.0, 1.0)
                            : 0.0;
    const double seekY = artY + 68.0;
    const double timeW = 38.0;
    DrawText(cr, FormatDurationMs(posMs), infoX, seekY - 2.0, timeW, 18.0, 10.5, false, 0.58, 0.58, 0.62, 1.0,
             TextAlign::Left, true, false);
    const double barX = infoX + timeW + 4.0;
    const double barW = std::max(60.0, infoW - timeW * 2.0 - 8.0);
    DrawSlider(cr, barX, seekY, barW, 14.0, frac,
               st.artColorValid ? st.artR : 0.96,
               st.artColorValid ? st.artG : 0.96,
               st.artColorValid ? st.artB : 0.98);
    if (st.media.canSeek && st.media.durationMs > 0) {
        AddHit(barX - 4.0, seekY - 5.0, barW + 8.0, 24.0, HitId::SeekBar);
    }
    DrawText(cr, st.media.durationMs > 0 ? FormatDurationMs(st.media.durationMs) : "--:--",
             barX + barW + 4.0, seekY - 2.0, timeW, 18.0, 10.5, false, 0.58, 0.58, 0.62, 1.0,
             TextAlign::Right, true, false);

    // Transport controls
    const double ctrlY = y + (st.showLyricsPanel ? 114.0 : 120.0);
    const double cx = x + w * 0.5;

    // Shuffle
    AddHit(cx - 110.0, ctrlY - 14.0, 28.0, 28.0, HitId::Shuffle);
    DrawShuffleIcon(cr, cx - 96.0, ctrlY, 14.0,
                    st.media.shuffle ? 0.45 : 0.68,
                    st.media.shuffle ? 0.85 : 0.68,
                    st.media.shuffle ? 1.0 : 0.72,
                    st.media.shuffle ? 1.0 : 0.85);

    // Prev
    AddHit(cx - 64.0, ctrlY - 16.0, 32.0, 32.0, HitId::Prev);
    DrawSkipIcon(cr, cx - 48.0, ctrlY, 15.0, false, 0.92, 0.92, 0.95);

    // Play/Pause primary pill
    cairo_set_source_rgba(cr, 0.97, 0.97, 0.98, 1.0);
    cairo_arc(cr, cx, ctrlY, 18.0, 0.0, 2.0 * kPi);
    cairo_fill(cr);
    if (st.media.playing) {
        DrawPauseIcon(cr, cx, ctrlY, 15.0, 0.05, 0.05, 0.06);
    } else {
        DrawPlayIcon(cr, cx + 1.0, ctrlY, 15.0, 0.05, 0.05, 0.06);
    }
    AddHit(cx - 18.0, ctrlY - 18.0, 36.0, 36.0, HitId::PlayPause);

    // Next
    AddHit(cx + 32.0, ctrlY - 16.0, 32.0, 32.0, HitId::Next);
    DrawSkipIcon(cr, cx + 48.0, ctrlY, 15.0, true, 0.92, 0.92, 0.95);

    // Loop
    const bool loopActive = (st.media.loopStatus != "None");
    AddHit(cx + 82.0, ctrlY - 14.0, 28.0, 28.0, HitId::Loop);
    DrawLoopIcon(cr, cx + 96.0, ctrlY, 15.0, st.media.loopStatus == "Track",
                 loopActive ? 0.45 : 0.68,
                 loopActive ? 0.85 : 0.68,
                 loopActive ? 1.0 : 0.72,
                 loopActive ? 1.0 : 0.85);

    // Optional synced lyrics panel
    if (st.showLyricsPanel) {
        const double lyY = y + 140.0;
        const double lyH = h - 142.0;
        RoundedRect(cr, x + 2.0, lyY, w - 4.0, std::max(40.0, lyH), 12.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.05);
        cairo_fill(cr);

        if (st.lyricsLoading) {
            DrawText(cr, "Fetching lyrics…", x, lyY, w, lyH, 12.0, false, 0.62, 0.62, 0.66, 1.0, TextAlign::Center);
        } else if (st.lyrics.empty()) {
            DrawText(cr, st.lyricsError.empty() ? "No lyrics found" : st.lyricsError,
                     x, lyY, w, lyH, 12.0, false, 0.56, 0.56, 0.60, 1.0, TextAlign::Center);
        } else {
            const int activeIdx = st.lyricsSynced ? ActiveLyricIndex(st.lyrics, posMs) : 0;
            const int centerIdx = std::max(0, activeIdx);
            const double rowH = 22.0;
            for (int off = -1; off <= 1; ++off) {
                const int idx = centerIdx + off;
                if (idx < 0 || idx >= static_cast<int>(st.lyrics.size())) continue;
                const bool isCur = (off == 0 && st.lyricsSynced);
                const double ry = lyY + lyH * 0.5 - rowH * 0.5 + off * rowH;
                DrawText(cr, st.lyrics[idx].text, x + 16.0, ry, w - 32.0, rowH,
                         isCur ? 13.5 : 11.5, isCur,
                         isCur ? 0.99 : 0.58, isCur ? 0.99 : 0.58, isCur ? 1.0 : 0.62,
                         isCur ? 1.0 : 0.72, TextAlign::Center);
            }
        }
    }
}

void NotchRenderer::DrawClockSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st) {
    // Segmented mode pills: Timer | Stopwatch | Focus
    const double segW = 246.0;
    const double segX = x + (w - segW) * 0.5;
    const double segY = y + 4.0;
    RoundedRect(cr, segX, segY, segW, 26.0, 13.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
    cairo_fill(cr);

    const char* labels[3] = {"Timer", "Stopwatch", "Focus"};
    const HitId ids[3] = {HitId::ModeTimer, HitId::ModeStopwatch, HitId::ModeFocus};
    const int curMode = static_cast<int>(st.timerMode);
    for (int i = 0; i < 3; ++i) {
        const double bw = segW / 3.0;
        const double bx = segX + i * bw;
        if (i == curMode) {
            RoundedRect(cr, bx + 2.0, segY + 2.0, bw - 4.0, 22.0, 11.0);
            cairo_set_source_rgba(cr, 0.95, 0.95, 0.97, 1.0);
            cairo_fill(cr);
        }
        DrawText(cr, labels[i], bx, segY, bw, 26.0, 11.5, i == curMode,
                 i == curMode ? 0.06 : 0.74, i == curMode ? 0.06 : 0.74, i == curMode ? 0.07 : 0.78, 1.0,
                 TextAlign::Center, false, false);
        AddHit(bx, segY, bw, 26.0, ids[i]);
    }

    // Arc progress ring (left) + readout (center)
    const double ringCx = x + 90.0;
    const double ringCy = y + h * 0.5 + 12.0;
    const double ringR = 42.0;
    cairo_set_line_width(cr, 5.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
    cairo_arc(cr, ringCx, ringCy, ringR, 0.0, 2.0 * kPi);
    cairo_stroke(cr);
    const double prog = st.timerMode == TimerMode::Stopwatch
                            ? (st.timer.running ? std::fmod(st.animTimeSec * 0.25, 1.0) : 0.0)
                            : std::clamp(static_cast<double>(st.timer.progress), 0.0, 1.0);
    cairo_set_source_rgba(cr, st.timer.alertActive ? 0.98 : 0.98,
                          st.timer.alertActive ? 0.34 : 0.68,
                          st.timer.alertActive ? 0.30 : 0.24, 0.96);
    if (prog > 0.001) {
        cairo_arc(cr, ringCx, ringCy, ringR, -kPi * 0.5, -kPi * 0.5 + prog * 2.0 * kPi);
        cairo_stroke(cr);
    }
    DrawText(cr, st.timerMode == TimerMode::Focus ? ("R" + std::to_string(st.timer.focusRound)) : FormatClock(st.clock24h),
             ringCx - 34.0, ringCy - 12.0, 68.0, 24.0, 12.5, true, 0.80, 0.80, 0.84, 1.0,
             TextAlign::Center, true, false);

    // Big time readout
    const double rx = x + 158.0;
    const std::string display = st.timerEditing ? (st.timer.formatted + "_") : st.timer.formatted;
    DrawText(cr, display, rx, y + 40.0, w - 168.0, 48.0, 38.0, true,
             st.timer.alertActive ? 1.0 : 0.97,
             st.timer.alertActive ? 0.45 : 0.97,
             st.timer.alertActive ? 0.40 : 0.99, 1.0, TextAlign::Left, true, false);

    if (!st.timer.statusLabel.empty()) {
        DrawText(cr, st.timer.statusLabel, rx + 2.0, y + 84.0, 200.0, 18.0, 11.5, false, 0.62, 0.62, 0.66);
    }

    // Presets & controls
    const double btnY = y + 114.0;
    double bx = rx;
    if (st.timer.alertActive) {
        RoundedRect(cr, bx, btnY, 120.0, 30.0, 15.0);
        cairo_set_source_rgba(cr, 0.96, 0.30, 0.28, 0.92);
        cairo_fill(cr);
        DrawText(cr, "Dismiss", bx, btnY, 120.0, 30.0, 12.0, true, 1.0, 1.0, 1.0, 1.0, TextAlign::Center);
        AddHit(bx, btnY, 120.0, 30.0, HitId::DismissAlert);
        return;
    }

    RoundedRect(cr, bx, btnY, 84.0, 30.0, 15.0);
    cairo_set_source_rgba(cr, 0.96, 0.96, 0.98, 1.0);
    cairo_fill(cr);
    DrawText(cr, st.timer.running ? "Pause" : "Start", bx, btnY, 84.0, 30.0, 12.0, true,
             0.05, 0.05, 0.06, 1.0, TextAlign::Center);
    AddHit(bx, btnY, 84.0, 30.0, HitId::TimerRun);
    bx += 92.0;

    RoundedRect(cr, bx, btnY, 66.0, 30.0, 15.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.12);
    cairo_fill(cr);
    DrawText(cr, "Reset", bx, btnY, 66.0, 30.0, 12.0, false, 0.90, 0.90, 0.92, 1.0, TextAlign::Center);
    AddHit(bx, btnY, 66.0, 30.0, HitId::TimerReset);
    bx += 76.0;

    if (st.timerMode == TimerMode::Timer) {
        const struct { const char* lbl; HitId id; } presets[] = {
            {"5m", HitId::Preset5},
            {"15m", HitId::Preset15},
            {"25m", HitId::Preset25},
            {"+1m", HitId::AddMin},
        };
        for (const auto& p : presets) {
            if (bx + 44.0 > x + w) break;
            RoundedRect(cr, bx, btnY, 44.0, 30.0, 15.0);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
            cairo_fill(cr);
            DrawText(cr, p.lbl, bx, btnY, 44.0, 30.0, 11.5, false, 0.85, 0.85, 0.88, 1.0, TextAlign::Center);
            AddHit(bx, btnY, 44.0, 30.0, p.id);
            bx += 50.0;
        }
    }
}

void NotchRenderer::DrawClipboardSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st) {
    // Sub-tabs: Files | Clipboard
    const double tabY = y + 2.0;
    const bool filesTab = (st.clipboardSubTab == 0);

    RoundedRect(cr, x, tabY, 174.0, 26.0, 13.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
    cairo_fill(cr);

    auto drawTab = [&](double tx, const std::string& label, bool active, HitId id) {
        if (active) {
            RoundedRect(cr, tx + 2.0, tabY + 2.0, 83.0, 22.0, 11.0);
            cairo_set_source_rgba(cr, 0.95, 0.95, 0.97, 1.0);
            cairo_fill(cr);
        }
        DrawText(cr, label, tx, tabY, 87.0, 26.0, 11.5, active,
                 active ? 0.06 : 0.74, active ? 0.06 : 0.74, active ? 0.07 : 0.78, 1.0, TextAlign::Center);
        AddHit(tx, tabY, 87.0, 26.0, id);
    };
    drawTab(x, "Files (" + std::to_string(st.shelfItems.size()) + ")", filesTab, HitId::SubTabFiles);
    drawTab(x + 87.0, "Clips (" + std::to_string(st.clips.size()) + ")", !filesTab, HitId::SubTabClips);

    // Right action buttons
    double ax = x + w;
    if (filesTab) {
        if (!st.shelfItems.empty()) {
            ax -= 58.0;
            RoundedRect(cr, ax, tabY, 58.0, 26.0, 13.0);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
            cairo_fill(cr);
            DrawText(cr, "Clear", ax, tabY, 58.0, 26.0, 11.5, false, 0.90, 0.90, 0.92, 1.0, TextAlign::Center);
            AddHit(ax, tabY, 58.0, 26.0, HitId::ShelfClear);

            const std::string zipLabel = st.selectedIds.empty()
                                             ? std::string("Zip")
                                             : ("Zip " + std::to_string(st.selectedIds.size()));
            const double zipW = st.selectedIds.empty() ? 56.0 : 68.0;
            ax -= (zipW + 8.0);
            RoundedRect(cr, ax, tabY, zipW, 26.0, 13.0);
            cairo_set_source_rgba(cr, 0.96, 0.96, 0.98, 1.0);
            cairo_fill(cr);
            DrawText(cr, zipLabel, ax, tabY, zipW, 26.0, 11.5, true, 0.05, 0.05, 0.06, 1.0, TextAlign::Center);
            AddHit(ax, tabY, zipW, 26.0, HitId::ShelfZip);
        }
    } else {
        ax -= 58.0;
        RoundedRect(cr, ax, tabY, 58.0, 26.0, 13.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
        cairo_fill(cr);
        DrawText(cr, "Clear", ax, tabY, 58.0, 26.0, 11.5, false, 0.90, 0.90, 0.92, 1.0, TextAlign::Center);
        AddHit(ax, tabY, 58.0, 26.0, HitId::ClipClear);

        ax -= 76.0;
        RoundedRect(cr, ax, tabY, 68.0, 26.0, 13.0);
        cairo_set_source_rgba(cr, st.clipPaused ? 0.98 : 1.0, st.clipPaused ? 0.65 : 1.0, st.clipPaused ? 0.22 : 1.0,
                              st.clipPaused ? 0.25 : 0.10);
        cairo_fill(cr);
        DrawText(cr, st.clipPaused ? "Resume" : "Pause", ax, tabY, 68.0, 26.0, 11.5, st.clipPaused,
                 st.clipPaused ? 1.0 : 0.88, st.clipPaused ? 0.78 : 0.88, st.clipPaused ? 0.42 : 0.90, 1.0, TextAlign::Center);
        AddHit(ax, tabY, 68.0, 26.0, HitId::ClipPause);
    }

    const double bodyY = y + 38.0;
    const double bodyH = h - 42.0;

    if (filesTab) {
        if (st.shelfItems.empty()) {
            cairo_save(cr);
            RoundedRect(cr, x + 2.0, bodyY + 4.0, w - 4.0, bodyH - 8.0, 16.0);
            const double dashes[] = {5.0, 5.0};
            cairo_set_dash(cr, dashes, 2, 0.0);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, st.isDragHover ? 0.65 : 0.18);
            cairo_set_line_width(cr, 1.4);
            cairo_stroke(cr);
            cairo_restore(cr);

            DrawText(cr, "Drop files here to stage them for quick dragging",
                     x, bodyY, w, bodyH, 12.5, false, 0.62, 0.62, 0.66, 1.0, TextAlign::Center);
            return;
        }

        const int cols = 3;
        const double gap = 8.0;
        const double tileW = (w - gap * (cols - 1)) / cols;
        const double tileH = 54.0;
        const int totalRows = (static_cast<int>(st.shelfItems.size()) + cols - 1) / cols;
        const int startIdx = std::clamp(st.shelfScroll, 0, std::max(0, totalRows - 2)) * cols;
        for (int idx = startIdx; idx < static_cast<int>(st.shelfItems.size()) && idx < startIdx + cols * 2; ++idx) {
            const ShelfItem& it = st.shelfItems[idx];
            const int local = idx - startIdx;
            const double tx = x + (local % cols) * (tileW + gap);
            const double ty = bodyY + 4.0 + (local / cols) * (tileH + gap);
            const bool selected = (st.selectedIds.count(it.id) > 0);
            RoundedRect(cr, tx, ty, tileW, tileH, 12.0);
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, selected ? 0.18 : 0.07);
            cairo_fill(cr);
            if (selected) {
                RoundedRect(cr, tx, ty, tileW, tileH, 12.0);
                cairo_set_source_rgba(cr, 0.45, 0.78, 1.0, 0.85);
                cairo_set_line_width(cr, 1.2);
                cairo_stroke(cr);
            }
            const char* badge = it.isZip ? "ZIP" : (it.isDir ? "DIR" : "FILE");
            RoundedRect(cr, tx + 8.0, ty + 10.0, 32.0, 20.0, 6.0);
            cairo_set_source_rgba(cr, it.isZip ? 0.98 : 0.38, it.isZip ? 0.72 : 0.65, it.isZip ? 0.25 : 0.98, 0.22);
            cairo_fill(cr);
            DrawText(cr, badge, tx + 8.0, ty + 10.0, 32.0, 20.0, 9.0, true, 0.92, 0.92, 0.95, 1.0, TextAlign::Center);

            DrawText(cr, it.name, tx + 46.0, ty + 7.0, tileW - 72.0, 20.0, 11.5, true, 0.95, 0.95, 0.97);
            std::string meta = FormatBytes(it.sizeBytes);
            if (it.dropsLeft > 0) meta += " · " + std::to_string(it.dropsLeft) + "×";
            DrawText(cr, meta, tx + 46.0, ty + 27.0, tileW - 60.0, 18.0, 10.0, false, 0.58, 0.58, 0.62);

            AddHit(tx, ty, tileW - 22.0, tileH, HitId::ShelfItem, it.id);
            DrawText(cr, "×", tx + tileW - 22.0, ty + 4.0, 18.0, 18.0, 12.0, false, 0.66, 0.66, 0.70, 1.0, TextAlign::Center);
            AddHit(tx + tileW - 24.0, ty, 24.0, 24.0, HitId::ShelfRemove, it.id);
        }
        return;
    }

    // Clipboard history list
    if (st.clips.empty()) {
        DrawText(cr, "Copied text appears here automatically",
                 x, bodyY, w, bodyH, 12.5, false, 0.60, 0.60, 0.64, 1.0, TextAlign::Center);
        return;
    }

    const double rowH = 38.0;
    const double gap = 6.0;
    const int maxRows = std::max(1, static_cast<int>((bodyH + gap) / (rowH + gap)));
    const int startIdx = std::clamp(st.clipScroll, 0, std::max(0, static_cast<int>(st.clips.size()) - maxRows));
    for (int i = 0; i < maxRows && (startIdx + i) < static_cast<int>(st.clips.size()); ++i) {
        const ClipEntry& c = st.clips[startIdx + i];
        const double ry = bodyY + 2.0 + i * (rowH + gap);
        const bool hovered = (st.hoverHitId == HitId::ClipItem && st.hoverHitData == c.id);
        RoundedRect(cr, x, ry, w, rowH, 10.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, hovered ? 0.13 : 0.06);
        cairo_fill(cr);

        std::string preview = c.text;
        std::replace(preview.begin(), preview.end(), '\n', ' ');
        std::replace(preview.begin(), preview.end(), '\r', ' ');
        DrawText(cr, preview, x + 12.0, ry, w - 102.0, rowH, 12.0, false, 0.93, 0.93, 0.95);

        AddHit(x, ry, w - 62.0, rowH, HitId::ClipItem, c.id);

        // Pin button
        DrawText(cr, c.pinned ? "★" : "☆", x + w - 58.0, ry, 24.0, rowH, 12.5, c.pinned,
                 c.pinned ? 0.98 : 0.56, c.pinned ? 0.78 : 0.56, c.pinned ? 0.25 : 0.60, 1.0, TextAlign::Center);
        AddHit(x + w - 58.0, ry, 24.0, rowH, HitId::ClipPin, c.id);

        // Delete button
        DrawText(cr, "×", x + w - 30.0, ry, 24.0, rowH, 13.0, false, 0.64, 0.64, 0.68, 1.0, TextAlign::Center);
        AddHit(x + w - 30.0, ry, 24.0, rowH, HitId::ClipDelete, c.id);
    }
}

void NotchRenderer::DrawControlsSlide(cairo_t* cr, double x, double y, double w, double h, const NotchViewState& st) {
    (void)h;
    const double leftW = w * 0.56;
    const double rightX = x + leftW + 16.0;
    const double rightW = w - leftW - 16.0;

    // Telemetry strip (CPU / RAM / Battery)
    const double statGap = 8.0;
    const double statW = (leftW - statGap * 2.0) / 3.0;
    auto drawStat = [&](int idx, const std::string& label, const std::string& val, double pct, double r, double g, double b) {
        const double sx = x + idx * (statW + statGap);
        RoundedRect(cr, sx, y + 4.0, statW, 50.0, 12.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
        cairo_fill(cr);
        DrawText(cr, label, sx + 10.0, y + 8.0, statW - 20.0, 16.0, 10.0, true, 0.58, 0.58, 0.62);
        DrawText(cr, val, sx + 10.0, y + 24.0, statW - 20.0, 22.0, 15.0, true, 0.96, 0.96, 0.98, 1.0,
                 TextAlign::Left, true);
        RoundedRect(cr, sx + 10.0, y + 46.0, (statW - 20.0) * std::clamp(pct, 0.0, 1.0), 3.0, 1.5);
        cairo_set_source_rgba(cr, r, g, b, 0.9);
        cairo_fill(cr);
    };
    drawStat(0, "CPU", std::to_string(st.cpuPct) + "%", st.cpuPct / 100.0, 0.42, 0.78, 1.0);
    drawStat(1, "RAM", std::to_string(st.ramPct) + "%", st.ramPct / 100.0, 0.64, 0.54, 1.0);
    if (st.battery.present) {
        const std::string bLbl = st.battery.charging ? "BAT +" : "BAT";
        drawStat(2, bLbl, std::to_string(st.battery.pct) + "%", st.battery.pct / 100.0,
                 st.battery.pct < 20 ? 0.98 : 0.34, st.battery.pct < 20 ? 0.36 : 0.88, 0.48);
    } else {
        drawStat(2, "POWER", "AC", 1.0, 0.34, 0.88, 0.52);
    }

    // Volume slider row
    const double volY = y + 70.0;
    RoundedRect(cr, x, volY, leftW, 34.0, 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
    cairo_fill(cr);
    DrawSpeakerIcon(cr, x + 20.0, volY + 17.0, 14.0, st.audio.muted, 0.92, 0.92, 0.95, 1.0);
    AddHit(x + 4.0, volY, 32.0, 34.0, HitId::MuteToggle);
    DrawSlider(cr, x + 42.0, volY + 10.0, leftW - 92.0, 14.0,
               st.audio.muted ? 0.0 : (st.audio.volumePct / 100.0), 0.96, 0.96, 0.98);
    AddHit(x + 38.0, volY + 2.0, leftW - 84.0, 30.0, HitId::VolSlider);
    DrawText(cr, std::to_string(st.audio.volumePct) + "%", x + leftW - 44.0, volY, 36.0, 34.0, 11.0, true,
             0.76, 0.76, 0.80, 1.0, TextAlign::Right, true, false);

    // Brightness slider row
    const double briY = y + 114.0;
    RoundedRect(cr, x, briY, leftW, 34.0, 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
    cairo_fill(cr);
    const bool hasBrightness = (st.brightnessPct >= 0);
    DrawSunIcon(cr, x + 20.0, briY + 17.0, 14.0,
                hasBrightness ? 0.98 : 0.48,
                hasBrightness ? 0.82 : 0.48,
                hasBrightness ? 0.36 : 0.52,
                hasBrightness ? 1.0 : 0.65);
    DrawSlider(cr, x + 42.0, briY + 10.0, leftW - 92.0, 14.0,
               hasBrightness ? (st.brightnessPct / 100.0) : 0.0,
               0.98, 0.82, 0.36);
    if (hasBrightness) {
        AddHit(x + 38.0, briY + 2.0, leftW - 84.0, 30.0, HitId::BrightSlider);
    }
    DrawText(cr, hasBrightness ? (std::to_string(st.brightnessPct) + "%") : std::string("N/A"),
             x + leftW - 44.0, briY, 36.0, 34.0, 11.0, true,
             hasBrightness ? 0.76 : 0.48, hasBrightness ? 0.76 : 0.48, hasBrightness ? 0.80 : 0.52,
             1.0, TextAlign::Right, true, false);

    // Right 2×2 quick toggles + Lock & Settings row
    const double tGap = 8.0;
    const double tw = (rightW - tGap) * 0.5;
    const double th = 42.0;

    auto drawTile = [&](int col, int row, const std::string& label, bool on, HitId id, int iconKind) {
        const double tx = rightX + col * (tw + tGap);
        const double ty = y + 4.0 + row * (th + tGap);
        RoundedRect(cr, tx, ty, tw, th, 12.0);
        if (on) {
            cairo_set_source_rgba(cr, 0.95, 0.95, 0.97, 0.94);
        } else {
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
        }
        cairo_fill(cr);
        const double ir = on ? 0.06 : 0.88;
        const double ig = on ? 0.06 : 0.88;
        const double ib = on ? 0.07 : 0.90;
        if (iconKind == 0) DrawWifiIcon(cr, tx + 20.0, ty + th * 0.5, 14.0, ir, ig, ib, 1.0);
        else if (iconKind == 1) DrawBtIcon(cr, tx + 20.0, ty + th * 0.5, 14.0, ir, ig, ib, 1.0);
        else if (iconKind == 2) DrawMicIcon(cr, tx + 20.0, ty + th * 0.5, 14.0, !on, ir, ig, ib, 1.0);
        else DrawMoonIcon(cr, tx + 20.0, ty + th * 0.5, 14.0, ir, ig, ib, 1.0);
        DrawText(cr, label, tx + 34.0, ty, tw - 40.0, th, 11.5, true, ir, ig, ib, 1.0);
        AddHit(tx, ty, tw, th, id);
    };

    std::string dndLabel = "DND";
    if (st.dnd && st.dndRemSec > 0) {
        const int64_t mins = (st.dndRemSec + 59) / 60;
        dndLabel = "DND " + std::to_string(mins) + "m";
    }
    drawTile(0, 0, "Wi-Fi", st.radios.wifiEnabled, HitId::WifiToggle, 0);
    drawTile(1, 0, "Bluetooth", st.radios.btEnabled, HitId::BtToggle, 1);
    drawTile(0, 1, st.audio.micMuted ? "Muted" : "Mic On", !st.audio.micMuted, HitId::MicToggle, 2);
    drawTile(1, 1, dndLabel, st.dnd, HitId::DndToggle, 3);

    // Bottom actions: Lock & Settings
    const double actY = y + 114.0;
    RoundedRect(cr, rightX, actY, tw, 34.0, 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
    cairo_fill(cr);
    DrawLockIcon(cr, rightX + 20.0, actY + 17.0, 13.0, 0.88, 0.88, 0.90, 1.0);
    DrawText(cr, "Lock", rightX + 34.0, actY, tw - 40.0, 34.0, 11.5, true, 0.90, 0.90, 0.92);
    AddHit(rightX, actY, tw, 34.0, HitId::LockBtn);

    const double sx = rightX + tw + tGap;
    RoundedRect(cr, sx, actY, tw, 34.0, 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08);
    cairo_fill(cr);
    DrawGearIcon(cr, sx + 20.0, actY + 17.0, 13.0, 0.88, 0.88, 0.90, 1.0);
    DrawText(cr, "Settings", sx + 34.0, actY, tw - 40.0, 34.0, 11.5, true, 0.90, 0.90, 0.92);
    AddHit(sx, actY, tw, 34.0, HitId::SettingsBtn);
}

void NotchRenderer::DrawLauncherOverlay(cairo_t* cr, const NotchBounds& b, const NotchViewState& st) {
    const double x = b.x + 18.0;
    const double w = b.w - 36.0;
    const double sy = b.y + 14.0;

    // Search bar
    RoundedRect(cr, x, sy, w, 40.0, 14.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.09);
    cairo_fill(cr);
    DrawSearchIcon(cr, x + 20.0, sy + 20.0, 15.0, 0.72, 0.72, 0.76, 1.0);
    if (st.launcherQuery.empty()) {
        DrawText(cr, "Search apps, files, math, units, or commands…",
                 x + 40.0, sy, w - 54.0, 40.0, 14.0, false, 0.50, 0.50, 0.55);
    } else {
        const bool caret = (static_cast<int>(st.animTimeSec * 2.0) % 2) == 0;
        DrawText(cr, st.launcherQuery + (caret ? "|" : ""),
                 x + 40.0, sy, w - 54.0, 40.0, 14.5, false, 0.98, 0.98, 0.99);
    }

    double ry = sy + 50.0;
    if (st.launcherCalcActive && !st.launcherAnswer.empty()) {
        RoundedRect(cr, x, ry, w, 44.0, 12.0);
        cairo_set_source_rgba(cr, 0.30, 0.68, 0.98, 0.16);
        cairo_fill(cr);
        DrawText(cr, st.launcherAnswer, x + 16.0, ry, w - 84.0, 44.0, 19.0, true, 0.98, 0.98, 1.0, 1.0,
                 TextAlign::Left, true);
        DrawText(cr, "Enter copies", x + w - 92.0, ry, 78.0, 44.0, 10.5, false, 0.65, 0.85, 1.0, 1.0,
                 TextAlign::Right);
        ry += 52.0;
    }

    const double rowH = 34.0;
    const int maxRows = std::max(1, static_cast<int>((b.y + b.h - 24.0 - ry) / (rowH + 3.0)));
    for (int i = 0; i < maxRows && i < static_cast<int>(st.launcherResults.size()); ++i) {
        const LItem& item = st.launcherResults[i];
        const bool sel = (i == st.launcherSel);
        RoundedRect(cr, x, ry, w, rowH, 10.0);
        if (sel) {
            cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.16);
            cairo_fill(cr);
        }
        std::string kindTag = item.tag;
        if (kindTag.empty()) {
            switch (item.kind) {
                case LKind::App: kindTag = "App"; break;
                case LKind::File: kindTag = "File"; break;
                case LKind::Calc: kindTag = "Calc"; break;
                case LKind::Web: kindTag = "Web"; break;
                case LKind::Command: kindTag = "Cmd"; break;
                case LKind::Power: kindTag = "Power"; break;
            }
        }
        DrawText(cr, item.title, x + 12.0, ry, w * 0.56, rowH, 12.5, sel, 0.96, 0.96, 0.98);
        if (!item.sub.empty()) {
            DrawText(cr, item.sub, x + w * 0.48, ry, w * 0.36, rowH, 11.0, false, 0.54, 0.54, 0.58, 1.0,
                     TextAlign::Right);
        }
        DrawText(cr, kindTag, x + w - 58.0, ry, 46.0, rowH, 10.0, true, 0.62, 0.62, 0.66, 1.0,
                 TextAlign::Right);
        AddHit(x, ry, w, rowH, HitId::LauncherRow, static_cast<uint32_t>(i));
        ry += rowH + 3.0;
    }

    DrawText(cr, "↑↓ navigate   Enter run   Esc close   mydock v" + std::string(kVersion),
             x, b.y + b.h - 20.0, w, 16.0, 10.0, false, 0.46, 0.46, 0.50, 1.0, TextAlign::Center);
}

void NotchRenderer::DrawNotifDrawer(cairo_t* cr, const NotchBounds& b, const NotchViewState& st) {
    const double x = b.x + 18.0;
    const double w = b.w - 36.0;
    const double y = b.y + 10.0;

    RoundedRect(cr, x, y, 60.0, 24.0, 12.0);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
    cairo_fill(cr);
    DrawText(cr, "← Back", x, y, 60.0, 24.0, 11.5, true, 0.90, 0.90, 0.92, 1.0, TextAlign::Center);
    AddHit(x, y, 60.0, 24.0, HitId::NotifBack);

    DrawText(cr, "Notifications", x + 70.0, y, 160.0, 24.0, 13.0, true, 0.96, 0.96, 0.98);

    double rx = x + w;
    if (!st.notifs.empty()) {
        rx -= 68.0;
        RoundedRect(cr, rx, y, 68.0, 24.0, 12.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
        cairo_fill(cr);
        DrawText(cr, "Clear all", rx, y, 68.0, 24.0, 11.0, false, 0.88, 0.88, 0.90, 1.0, TextAlign::Center);
        AddHit(rx, y, 68.0, 24.0, HitId::NotifClearAll);
    }
    rx -= 76.0;
    RoundedRect(cr, rx, y, 68.0, 24.0, 12.0);
    cairo_set_source_rgba(cr, st.dnd ? 0.55 : 1.0, st.dnd ? 0.45 : 1.0, st.dnd ? 0.98 : 1.0, st.dnd ? 0.28 : 0.10);
    cairo_fill(cr);
    DrawText(cr, st.dnd ? "DND On" : "DND Off", rx, y, 68.0, 24.0, 11.0, st.dnd, 0.94, 0.94, 0.96, 1.0, TextAlign::Center);
    AddHit(rx, y, 68.0, 24.0, HitId::DndToggle);

    const double listY = y + 36.0;
    const double listH = b.y + b.h - listY - 12.0;
    if (st.notifs.empty()) {
        DrawText(cr, "All caught up", x, listY, w, listH, 13.0, false, 0.58, 0.58, 0.62, 1.0, TextAlign::Center);
        return;
    }

    const double rowH = 44.0;
    const double gap = 6.0;
    const int maxRows = std::max(1, static_cast<int>((listH + gap) / (rowH + gap)));
    const int startIdx = std::clamp(st.notifScroll, 0, std::max(0, static_cast<int>(st.notifs.size()) - maxRows));
    for (int i = 0; i < maxRows && (startIdx + i) < static_cast<int>(st.notifs.size()); ++i) {
        const NotifItem& n = st.notifs[startIdx + i];
        const double ry = listY + i * (rowH + gap);
        RoundedRect(cr, x, ry, w, rowH, 12.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.07);
        cairo_fill(cr);

        const std::string title = n.appName + (n.summary.empty() ? "" : "  ·  " + n.summary);
        DrawText(cr, title, x + 12.0, ry + 5.0, w - 84.0, 18.0, 11.5, true, 0.96, 0.96, 0.98);
        DrawText(cr, n.body, x + 12.0, ry + 22.0, w - 84.0, 18.0, 11.0, false, 0.64, 0.64, 0.68);
        DrawText(cr, RelativeTime(n.epochSec), x + w - 68.0, ry + 5.0, 38.0, 18.0, 10.0, false,
                 0.52, 0.52, 0.56, 1.0, TextAlign::Right);
        DrawText(cr, "×", x + w - 26.0, ry + 10.0, 20.0, 24.0, 13.0, false,
                 0.68, 0.68, 0.72, 1.0, TextAlign::Center);
        AddHit(x + w - 28.0, ry, 28.0, rowH, HitId::NotifDismiss, n.id);
    }
}

}  // namespace mydock::linux_app
