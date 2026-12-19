#include "core/LyricsParser.hpp"

#include <algorithm>
#include <cctype>

namespace mydock::linux_app {
namespace {

bool ParseTimestamp(std::string_view tag, int64_t& outMs) {
    // Expects "mm:ss", "mm:ss.x", "mm:ss.xx", or "mm:ss.xxx" (also accepts ':xx' as fraction).
    size_t i = 0;
    if (i >= tag.size() || !std::isdigit(static_cast<unsigned char>(tag[i]))) return false;
    int64_t mins = 0;
    while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
        mins = mins * 10 + (tag[i] - '0');
        ++i;
    }
    if (i >= tag.size() || tag[i] != ':') return false;
    ++i;
    if (i >= tag.size() || !std::isdigit(static_cast<unsigned char>(tag[i]))) return false;
    int64_t secs = 0;
    while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
        secs = secs * 10 + (tag[i] - '0');
        ++i;
    }
    int64_t fracMs = 0;
    if (i < tag.size() && (tag[i] == '.' || tag[i] == ':')) {
        ++i;
        int64_t scale = 100;
        bool anyFrac = false;
        while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
            anyFrac = true;
            if (scale > 0) {
                fracMs += (tag[i] - '0') * scale;
                scale /= 10;
            }
            ++i;
        }
        if (!anyFrac) return false;
    }
    if (i != tag.size()) return false;
    outMs = mins * 60000LL + secs * 1000LL + fracMs;
    return true;
}

std::string_view TrimWs(std::string_view sv) {
    size_t a = 0;
    size_t b = sv.size();
    while (a < b && (sv[a] == ' ' || sv[a] == '\t')) ++a;
    while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r')) --b;
    return sv.substr(a, b - a);
}

}  // namespace

std::vector<LyricLine> ParseLrc(std::string_view lrc) {
    std::vector<LyricLine> out;
    size_t pos = 0;
    while (pos < lrc.size()) {
        size_t eol = lrc.find('\n', pos);
        if (eol == std::string_view::npos) eol = lrc.size();
        const std::string_view line = lrc.substr(pos, eol - pos);
        pos = eol + 1;

        std::vector<int64_t> stamps;
        size_t i = 0;
        while (i < line.size() && line[i] == '[') {
            const size_t close = line.find(']', i + 1);
            if (close == std::string_view::npos) break;
            int64_t ms = 0;
            if (ParseTimestamp(line.substr(i + 1, close - i - 1), ms)) {
                stamps.push_back(ms);
                i = close + 1;
            } else {
                // Non-timestamp tag like [ar:Artist] or [ti:Title]; stop parsing tags on this line.
                break;
            }
        }
        if (stamps.empty()) continue;

        const std::string_view text = TrimWs(line.substr(i));
        if (text.empty()) continue;

        for (int64_t ms : stamps) {
            out.push_back(LyricLine{ms, std::string(text)});
        }
    }

    std::stable_sort(out.begin(), out.end(),
                     [](const LyricLine& a, const LyricLine& b) { return a.timeMs < b.timeMs; });
    return out;
}

int ActiveLyricIndex(const std::vector<LyricLine>& lines, int64_t posMs) {
    if (lines.empty() || posMs < lines.front().timeMs) return -1;
    const auto it = std::upper_bound(
        lines.begin(), lines.end(), posMs,
        [](int64_t value, const LyricLine& line) { return value < line.timeMs; });
    return static_cast<int>(it - lines.begin()) - 1;
}

std::string UrlEncode(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

std::string BuildLrclibGetUrl(std::string_view artist, std::string_view track, int durationSec) {
    std::string url = "https://lrclib.net/api/get?artist_name=" + UrlEncode(artist) +
                      "&track_name=" + UrlEncode(track);
    if (durationSec > 0) {
        url += "&duration=" + std::to_string(durationSec);
    }
    return url;
}

std::string BuildLrclibSearchUrl(std::string_view query) {
    return "https://lrclib.net/api/search?q=" + UrlEncode(query);
}

}  // namespace mydock::linux_app
