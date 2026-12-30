#include "core/LyricsParser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

namespace mydock::linux_app {
namespace {

bool ParseTimestamp(std::string_view tag, int64_t& outMs) {
    // Expects "mm:ss", "mm:ss.x", "mm:ss.xx", or "mm:ss.xxx" (also accepts ':xx' as fraction).
    size_t i = 0;
    if (i >= tag.size() || !std::isdigit(static_cast<unsigned char>(tag[i]))) return false;
    int64_t mins = 0;
    while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
        if (mins > 100000) return false;
        mins = mins * 10 + (tag[i] - '0');
        ++i;
    }
    if (i >= tag.size() || tag[i] != ':') return false;
    ++i;
    if (i >= tag.size() || !std::isdigit(static_cast<unsigned char>(tag[i]))) return false;
    int64_t secs = 0;
    while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
        if (secs > 100000) return false;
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

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((cp >> 6) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | ((cp >> 18) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

bool ParseHex4(std::string_view s, size_t pos, uint32_t& out) {
    if (pos + 4 > s.size()) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) {
        const char ch = s[pos + i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= static_cast<uint32_t>(ch - '0');
        else if (ch >= 'a' && ch <= 'f') v |= static_cast<uint32_t>(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') v |= static_cast<uint32_t>(ch - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

class LrcJsonReader {
public:
    explicit LrcJsonReader(std::string_view s) : s_(s) {}

    struct Candidate {
        std::string synced;
        std::string plain;
        double duration = -1.0;
    };

    bool ParseRoot(std::vector<Candidate>& out) {
        SkipWs();
        if (p_ >= s_.size()) return false;
        if (s_[p_] == '{') {
            Candidate c;
            if (!ParseObject(c)) return false;
            out.push_back(std::move(c));
            return true;
        }
        if (s_[p_] == '[') {
            ++p_;
            SkipWs();
            if (p_ < s_.size() && s_[p_] == ']') {
                ++p_;
                return true;
            }
            for (;;) {
                SkipWs();
                if (p_ >= s_.size()) return false;
                if (s_[p_] == '{') {
                    Candidate c;
                    if (!ParseObject(c)) return false;
                    out.push_back(std::move(c));
                } else {
                    if (!SkipValue(0)) return false;
                }
                SkipWs();
                if (p_ >= s_.size()) return false;
                if (s_[p_] == ',') {
                    ++p_;
                    continue;
                }
                if (s_[p_] == ']') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        return false;
    }

private:
    void SkipWs() {
        while (p_ < s_.size() &&
               (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\r' || s_[p_] == '\n')) {
            ++p_;
        }
    }

    bool ParseString(std::string& out) {
        if (p_ >= s_.size() || s_[p_] != '"') return false;
        ++p_;
        out.clear();
        while (p_ < s_.size()) {
            const char c = s_[p_++];
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (p_ >= s_.size()) return false;
            const char e = s_[p_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!ParseHex4(s_, p_, cp)) return false;
                    p_ += 4;
                    if (cp >= 0xD800u && cp <= 0xDBFFu && p_ + 6 <= s_.size() &&
                        s_[p_] == '\\' && s_[p_ + 1] == 'u') {
                        uint32_t lo = 0;
                        if (ParseHex4(s_, p_ + 2, lo) && lo >= 0xDC00u && lo <= 0xDFFFu) {
                            p_ += 6;
                            cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                        }
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default:
                    out.push_back(e);
                    break;
            }
        }
        return false;
    }

    bool ParseNumber(double& out) {
        const size_t start = p_;
        if (p_ < s_.size() && s_[p_] == '-') ++p_;
        if (p_ >= s_.size()) return false;
        while (p_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[p_])) ||
                                  s_[p_] == '.' || s_[p_] == 'e' || s_[p_] == 'E' ||
                                  s_[p_] == '+' || s_[p_] == '-')) {
            if ((s_[p_] == '+' || s_[p_] == '-') && p_ > start &&
                s_[p_ - 1] != 'e' && s_[p_ - 1] != 'E') {
                break;
            }
            ++p_;
        }
        if (p_ == start) return false;
        const std::string token(s_.substr(start, p_ - start));
        char* end = nullptr;
        const double v = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(v)) return false;
        out = v;
        return true;
    }

    bool SkipValue(int depth) {
        if (depth > 32) return false;
        SkipWs();
        if (p_ >= s_.size()) return false;
        const char c = s_[p_];
        if (c == '"') {
            std::string dummy;
            return ParseString(dummy);
        }
        if (c == '{') {
            ++p_;
            SkipWs();
            if (p_ < s_.size() && s_[p_] == '}') {
                ++p_;
                return true;
            }
            for (;;) {
                SkipWs();
                std::string k;
                if (!ParseString(k)) return false;
                SkipWs();
                if (p_ >= s_.size() || s_[p_++] != ':') return false;
                if (!SkipValue(depth + 1)) return false;
                SkipWs();
                if (p_ >= s_.size()) return false;
                if (s_[p_] == ',') {
                    ++p_;
                    continue;
                }
                if (s_[p_] == '}') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            SkipWs();
            if (p_ < s_.size() && s_[p_] == ']') {
                ++p_;
                return true;
            }
            for (;;) {
                if (!SkipValue(depth + 1)) return false;
                SkipWs();
                if (p_ >= s_.size()) return false;
                if (s_[p_] == ',') {
                    ++p_;
                    continue;
                }
                if (s_[p_] == ']') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        if (s_.substr(p_).starts_with("true")) {
            p_ += 4;
            return true;
        }
        if (s_.substr(p_).starts_with("false")) {
            p_ += 5;
            return true;
        }
        if (s_.substr(p_).starts_with("null")) {
            p_ += 4;
            return true;
        }
        double dummy = 0.0;
        return ParseNumber(dummy);
    }

    bool ParseObject(Candidate& c) {
        if (p_ >= s_.size() || s_[p_] != '{') return false;
        ++p_;
        SkipWs();
        if (p_ < s_.size() && s_[p_] == '}') {
            ++p_;
            return true;
        }
        for (;;) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (p_ >= s_.size() || s_[p_++] != ':') return false;
            SkipWs();
            if (p_ >= s_.size()) return false;

            if (key == "syncedLyrics" && s_[p_] == '"') {
                if (!ParseString(c.synced)) return false;
            } else if (key == "plainLyrics" && s_[p_] == '"') {
                if (!ParseString(c.plain)) return false;
            } else if (key == "duration" &&
                       (std::isdigit(static_cast<unsigned char>(s_[p_])) || s_[p_] == '-')) {
                double d = -1.0;
                if (!ParseNumber(d)) return false;
                c.duration = d;
            } else {
                if (!SkipValue(1)) return false;
            }

            SkipWs();
            if (p_ >= s_.size()) return false;
            if (s_[p_] == ',') {
                ++p_;
                continue;
            }
            if (s_[p_] == '}') {
                ++p_;
                return true;
            }
            return false;
        }
    }

    std::string_view s_;
    size_t p_ = 0;
};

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

std::string CleanTrackTitle(std::string_view title) {
    const std::string orig(TrimWs(title));
    if (orig.empty()) return {};

    std::string t = orig;
    for (;;) {
        const size_t a = t.find_last_of("([");
        if (a == std::string::npos || a == 0) break;
        t.erase(a);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '-' || t.back() == '|')) {
            t.pop_back();
        }
    }
    const size_t bar = t.find(" | ");
    if (bar != std::string::npos && bar > 0) {
        t.erase(bar);
    }
    while (!t.empty() && (t.back() == ' ' || t.back() == '\t')) {
        t.pop_back();
    }
    return t.empty() ? orig : t;
}

bool PickBestLrclibResult(std::string_view json, int durationSec, std::string& outLyrics, bool& outSynced) {
    outLyrics.clear();
    outSynced = false;

    std::vector<LrcJsonReader::Candidate> candidates;
    LrcJsonReader reader(json);
    if (!reader.ParseRoot(candidates) || candidates.empty()) {
        return false;
    }

    double bestSyncedDiff = 1e18;
    std::string bestSynced;
    double bestPlainDiff = 1e18;
    std::string bestPlain;
    std::string fallbackPlain;

    for (auto& c : candidates) {
        const bool hasDur = (durationSec > 0 && c.duration > 0.0);
        const double diff = hasDur ? std::fabs(c.duration - static_cast<double>(durationSec)) : 0.0;

        if (!c.synced.empty()) {
            if (!hasDur || diff <= 8.0) {
                if (diff < bestSyncedDiff) {
                    bestSyncedDiff = diff;
                    bestSynced = std::move(c.synced);
                }
            }
        }
        if (!c.plain.empty()) {
            if (fallbackPlain.empty()) {
                fallbackPlain = c.plain;
            }
            if (!hasDur || diff <= 8.0) {
                if (diff < bestPlainDiff) {
                    bestPlainDiff = diff;
                    bestPlain = std::move(c.plain);
                }
            }
        }
    }

    if (!bestSynced.empty()) {
        outLyrics = std::move(bestSynced);
        outSynced = true;
        return true;
    }
    if (!bestPlain.empty()) {
        outLyrics = std::move(bestPlain);
        outSynced = false;
        return true;
    }
    if (!fallbackPlain.empty()) {
        outLyrics = std::move(fallbackPlain);
        outSynced = false;
        return true;
    }
    return false;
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
