#include "core/Config.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace mydock::linux_app {
namespace {

constexpr size_t kMaxConfigBytes = 1u << 20;  // 1 MiB

struct JVal {
    enum class Type { Null, Bool, Num, Str, Arr, Obj };
    Type type = Type::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;

    const JVal* Get(const char* key) const {
        if (type != Type::Obj) return nullptr;
        for (const auto& kv : o) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& input) : p_(input.data()), e_(input.data() + input.size()) {}

    bool Parse(JVal& out) {
        if (!ParseValue(out, 0)) return false;
        SkipWs();
        return p_ == e_;
    }

private:
    const char* p_;
    const char* e_;

    void SkipWs() {
        while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r' || *p_ == '\n')) ++p_;
    }

    bool MatchLiteral(const char* lit) {
        const size_t n = std::strlen(lit);
        if (static_cast<size_t>(e_ - p_) < n || std::strncmp(p_, lit, n) != 0) return false;
        p_ += n;
        return true;
    }

    static void AppendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80u) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800u) {
            out += static_cast<char>(0xC0u | (cp >> 6));
            out += static_cast<char>(0x80u | (cp & 0x3Fu));
        } else if (cp < 0x10000u) {
            out += static_cast<char>(0xE0u | (cp >> 12));
            out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            out += static_cast<char>(0x80u | (cp & 0x3Fu));
        } else if (cp <= 0x10FFFFu) {
            out += static_cast<char>(0xF0u | (cp >> 18));
            out += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            out += static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }

    bool ParseHex4(unsigned& v) {
        if (e_ - p_ < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p_++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool ParseString(std::string& out) {
        if (p_ >= e_ || *p_ != '"') return false;
        ++p_;
        out.clear();
        while (p_ < e_ && *p_ != '"') {
            const unsigned char c = static_cast<unsigned char>(*p_++);
            if (c < 0x20u) return false;  // unescaped control char invalid in JSON
            if (c != '\\') {
                out += static_cast<char>(c);
                continue;
            }
            if (p_ >= e_) return false;
            const char x = *p_++;
            switch (x) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = 0;
                    if (!ParseHex4(cp)) return false;
                    if (cp >= 0xD800u && cp < 0xDC00u) {
                        if (e_ - p_ < 6 || p_[0] != '\\' || p_[1] != 'u') return false;
                        p_ += 2;
                        unsigned lo = 0;
                        if (!ParseHex4(lo) || lo < 0xDC00u || lo >= 0xE000u) return false;
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    } else if (cp >= 0xDC00u && cp < 0xE000u) {
                        return false;
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        if (p_ >= e_) return false;
        ++p_;
        return true;
    }

    bool ParseNumber(double& out) {
        const char* start = p_;
        if (p_ < e_ && *p_ == '-') ++p_;
        if (p_ >= e_) return false;
        if (*p_ == '0') {
            ++p_;
        } else if (std::isdigit(static_cast<unsigned char>(*p_))) {
            while (p_ < e_ && std::isdigit(static_cast<unsigned char>(*p_))) ++p_;
        } else {
            return false;
        }
        if (p_ < e_ && *p_ == '.') {
            ++p_;
            if (p_ >= e_ || !std::isdigit(static_cast<unsigned char>(*p_))) return false;
            while (p_ < e_ && std::isdigit(static_cast<unsigned char>(*p_))) ++p_;
        }
        if (p_ < e_ && (*p_ == 'e' || *p_ == 'E')) {
            ++p_;
            if (p_ < e_ && (*p_ == '+' || *p_ == '-')) ++p_;
            if (p_ >= e_ || !std::isdigit(static_cast<unsigned char>(*p_))) return false;
            while (p_ < e_ && std::isdigit(static_cast<unsigned char>(*p_))) ++p_;
        }
        std::string token(start, static_cast<size_t>(p_ - start));
        char* end = nullptr;
        errno = 0;
        const double val = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(val)) return false;
        out = val;
        return true;
    }

    bool ParseValue(JVal& v, int depth) {
        if (depth > 32) return false;
        SkipWs();
        if (p_ >= e_) return false;
        const char c = *p_;
        if (c == '{') {
            ++p_;
            v.type = JVal::Type::Obj;
            SkipWs();
            if (p_ < e_ && *p_ == '}') {
                ++p_;
                return true;
            }
            for (;;) {
                SkipWs();
                std::string key;
                if (!ParseString(key)) return false;
                SkipWs();
                if (p_ >= e_ || *p_++ != ':') return false;
                JVal child;
                if (!ParseValue(child, depth + 1)) return false;
                v.o.emplace_back(std::move(key), std::move(child));
                SkipWs();
                if (p_ >= e_) return false;
                if (*p_ == ',') {
                    ++p_;
                    continue;
                }
                if (*p_ == '}') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            v.type = JVal::Type::Arr;
            SkipWs();
            if (p_ < e_ && *p_ == ']') {
                ++p_;
                return true;
            }
            for (;;) {
                JVal child;
                if (!ParseValue(child, depth + 1)) return false;
                v.a.push_back(std::move(child));
                SkipWs();
                if (p_ >= e_) return false;
                if (*p_ == ',') {
                    ++p_;
                    continue;
                }
                if (*p_ == ']') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        if (c == '"') {
            v.type = JVal::Type::Str;
            return ParseString(v.s);
        }
        if (MatchLiteral("true")) {
            v.type = JVal::Type::Bool;
            v.b = true;
            return true;
        }
        if (MatchLiteral("false")) {
            v.type = JVal::Type::Bool;
            v.b = false;
            return true;
        }
        if (MatchLiteral("null")) {
            v.type = JVal::Type::Null;
            return true;
        }
        v.type = JVal::Type::Num;
        return ParseNumber(v.n);
    }
};

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string EscapeJson(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 2);
    out += '"';
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
    }
    out += '"';
    return out;
}

const char* JsonBool(bool v) {
    return v ? "true" : "false";
}

std::string FormatStrList(const std::vector<std::string>& v) {
    std::string out = "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) out += ", ";
        out += EscapeJson(v[i]);
    }
    out += ']';
    return out;
}

void ReadBool(const JVal& root, const char* key, bool& dst) {
    if (const JVal* v = root.Get(key); v && v->type == JVal::Type::Bool) dst = v->b;
}

void ReadInt(const JVal& root, const char* key, int& dst, int lo, int hi) {
    if (const JVal* v = root.Get(key); v && v->type == JVal::Type::Num) {
        dst = static_cast<int>(std::clamp(std::lround(v->n), static_cast<long>(lo), static_cast<long>(hi)));
    }
}

void ReadStr(const JVal& root, const char* key, std::string& dst, bool allowEmpty = false) {
    if (const JVal* v = root.Get(key); v && v->type == JVal::Type::Str && (allowEmpty || !v->s.empty())) {
        dst = v->s;
    }
}

void ReadLowerList(const JVal& root, const char* key, std::vector<std::string>& dst) {
    const JVal* v = root.Get(key);
    if (!v || v->type != JVal::Type::Arr) return;
    dst.clear();
    for (const auto& elem : v->a) {
        if (elem.type == JVal::Type::Str && !elem.s.empty()) {
            dst.push_back(ToLowerAscii(elem.s));
        }
    }
}

void ReadStrList(const JVal& root, const char* key, std::vector<std::string>& dst) {
    const JVal* v = root.Get(key);
    if (!v || v->type != JVal::Type::Arr) return;
    dst.clear();
    for (const auto& elem : v->a) {
        if (elem.type == JVal::Type::Str && !elem.s.empty()) {
            dst.push_back(elem.s);
        }
    }
}

bool WriteAll(int fd, const char* data, size_t len) {
    size_t written = 0;
    while (written < len) {
        const ssize_t n = ::write(fd, data + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        written += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

Config::Config() {
    browserExes = {
        "google-chrome", "chrome",    "chromium",  "brave",      "firefox",
        "zen",           "opera",     "vivaldi",   "librewolf",  "floorp",
        "waterfox",      "thorium",   "epiphany",  "microsoft-edge", "chrome.exe",
        "firefox.exe",   "brave.exe", "msedge.exe"
    };
    mediaExes = {
        "vlc", "mpv", "spotify", "celluloid", "totem", "smplayer", "haruna",
        "rhythmbox", "strawberry", "audacious"
    };
    clipExcludeExes = {
        "keepassxc", "keepass", "1password", "bitwarden", "lastpass",
        "dashlane", "enpass", "nordpass", "roboform"
    };
    slides = {
        {"clipboard", true},
        {"music", true},
        {"clock", true},
        {"controls", true},
    };
}

std::vector<std::string> Config::EnabledSlides() const {
    std::vector<std::string> out;
    for (const auto& s : slides) {
        if (s.enabled) out.push_back(s.id);
    }
    return out;
}

std::string Config::Path() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/mydock/config.json";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::string(home) + "/.config/mydock/config.json";
    }
    return "/tmp/mydock/config.json";
}

bool Config::Load(const std::string& overridePath) {
    const std::string path = overridePath.empty() ? Path() : overridePath;
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return Save(path);
        return false;
    }

    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        static_cast<uint64_t>(st.st_size) > kMaxConfigBytes) {
        ::close(fd);
        return false;
    }

    std::string text;
    text.reserve(static_cast<size_t>(st.st_size));
    char buf[4096];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            return false;
        }
        if (n == 0) break;
        if (text.size() + static_cast<size_t>(n) > kMaxConfigBytes) {
            ::close(fd);
            return false;
        }
        text.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);

    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEFu &&
        static_cast<unsigned char>(text[1]) == 0xBBu &&
        static_cast<unsigned char>(text[2]) == 0xBFu) {
        text.erase(0, 3);
    }

    JVal root;
    if (!JsonParser(text).Parse(root) || root.type != JVal::Type::Obj) return false;

    Config c;
    ReadBool(root, "expandOnHover", c.expandOnHover);
    ReadInt(root, "hoverDelayMs", c.hoverDelayMs, 100, 500);
    ReadBool(root, "browserClickThrough", c.browserClickThrough);
    ReadBool(root, "gameDormantMode", c.gameDormantMode);
    {
        const std::vector<std::string> defaults = c.browserExes;
        ReadLowerList(root, "browserExes", c.browserExes);
        for (const auto& d : defaults) {
            if (std::find(c.browserExes.begin(), c.browserExes.end(), d) == c.browserExes.end()) {
                c.browserExes.push_back(d);
            }
        }
    }
    ReadLowerList(root, "mediaExes", c.mediaExes);
    ReadLowerList(root, "gameExes", c.gameExes);
    ReadBool(root, "showLyricsOnMinimizedDock", c.showLyricsOnMinimizedDock);
    ReadInt(root, "autoCleanAfterDrops", c.autoCleanAfterDrops, 0, 20);
    ReadBool(root, "showTimerOnMinimizedDock", c.showTimerOnMinimizedDock);
    ReadStr(root, "launcherHotkey", c.launcherHotkey);
    ReadStr(root, "micMuteHotkey", c.micMuteHotkey);
    ReadStr(root, "hideHotkey", c.hideHotkey);
    ReadStr(root, "lyricsHotkey", c.lyricsHotkey);
    ReadStr(root, "clipboardHotkey", c.clipboardHotkey);
    ReadLowerList(root, "clipExcludeExes", c.clipExcludeExes);
    ReadInt(root, "monitorIndex", c.monitorIndex, 0, 15);
    ReadInt(root, "offsetX", c.offsetX, -4000, 4000);
    ReadStr(root, "theme", c.theme);
    ReadBool(root, "uiSounds", c.uiSounds);
    ReadBool(root, "idleClock", c.idleClock);
    ReadBool(root, "clock24h", c.clock24h);
    ReadInt(root, "focusWorkMin", c.focusWorkMin, 1, 180);
    ReadInt(root, "focusBreakMin", c.focusBreakMin, 1, 60);
    ReadInt(root, "focusLongMin", c.focusLongMin, 1, 120);
    ReadInt(root, "notifPreview", c.notifPreview, 0, 2);
    ReadInt(root, "mediaStaleMin", c.mediaStaleMin, 0, 720);
    ReadBool(root, "notifListen", c.notifListen);
    ReadStrList(root, "searchFolders", c.searchFolders);
    ReadStrList(root, "webPrefixes", c.webPrefixes);
    ReadStrList(root, "launcherRecent", c.launcherRecent);
    if (c.launcherRecent.size() > 30) c.launcherRecent.resize(30);
    ReadStrList(root, "launcherPins", c.launcherPins);
    if (c.launcherPins.size() > 12) c.launcherPins.resize(12);
    ReadLowerList(root, "notifRules", c.notifRules);
    ReadBool(root, "updateCheck", c.updateCheck);
    ReadInt(root, "lastUpdateDay", c.lastUpdateDay, 0, 1000000);
    ReadStr(root, "updateSeen", c.updateSeen, true);
    ReadBool(root, "trayIcon", c.trayIcon);

    if (const JVal* sl = root.Get("slides"); sl && sl->type == JVal::Type::Arr) {
        std::vector<SlideEntry> parsed;
        for (const auto& elem : sl->a) {
            const JVal* id = elem.Get("id");
            if (!id || id->type != JVal::Type::Str || id->s.empty()) continue;
            SlideEntry entry;
            entry.id = ToLowerAscii(id->s);
            if (const JVal* en = elem.Get("enabled"); en && en->type == JVal::Type::Bool) {
                entry.enabled = en->b;
            }
            const bool dup = std::any_of(parsed.begin(), parsed.end(),
                                         [&](const SlideEntry& x) { return x.id == entry.id; });
            if (!dup) parsed.push_back(std::move(entry));
        }
        if (std::none_of(parsed.begin(), parsed.end(),
                         [](const SlideEntry& x) { return x.id == "clipboard"; })) {
            parsed.insert(parsed.begin(), SlideEntry{"clipboard", true});
        }
        for (const auto& def : c.slides) {
            if (std::none_of(parsed.begin(), parsed.end(),
                             [&](const SlideEntry& x) { return x.id == def.id; })) {
                parsed.push_back(def);
            }
        }
        parsed.erase(std::remove_if(parsed.begin(), parsed.end(),
                                    [](const SlideEntry& x) { return x.id == "launcher"; }),
                     parsed.end());
        c.slides = std::move(parsed);
    }

    *this = std::move(c);
    return true;
}

bool Config::Save(const std::string& overridePath) const {
    const std::string path = overridePath.empty() ? Path() : overridePath;
    const fs::path target(path);
    if (target.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);
        if (ec) return false;
    }

    std::string j = "{\n";
    j += std::string("  \"expandOnHover\": ") + JsonBool(expandOnHover) + ",\n";
    j += "  \"hoverDelayMs\": " + std::to_string(hoverDelayMs) + ",\n";
    j += std::string("  \"browserClickThrough\": ") + JsonBool(browserClickThrough) + ",\n";
    j += std::string("  \"gameDormantMode\": ") + JsonBool(gameDormantMode) + ",\n";
    j += "  \"browserExes\": " + FormatStrList(browserExes) + ",\n";
    j += "  \"mediaExes\": " + FormatStrList(mediaExes) + ",\n";
    j += "  \"gameExes\": " + FormatStrList(gameExes) + ",\n";
    j += "  \"slides\": [";
    for (size_t i = 0; i < slides.size(); ++i) {
        if (i) j += ", ";
        j += "{\"id\": " + EscapeJson(slides[i].id) + ", \"enabled\": " + JsonBool(slides[i].enabled) + "}";
    }
    j += "],\n";
    j += std::string("  \"showLyricsOnMinimizedDock\": ") + JsonBool(showLyricsOnMinimizedDock) + ",\n";
    j += "  \"autoCleanAfterDrops\": " + std::to_string(autoCleanAfterDrops) + ",\n";
    j += std::string("  \"showTimerOnMinimizedDock\": ") + JsonBool(showTimerOnMinimizedDock) + ",\n";
    j += "  \"launcherHotkey\": " + EscapeJson(launcherHotkey) + ",\n";
    j += "  \"micMuteHotkey\": " + EscapeJson(micMuteHotkey) + ",\n";
    j += "  \"hideHotkey\": " + EscapeJson(hideHotkey) + ",\n";
    j += "  \"lyricsHotkey\": " + EscapeJson(lyricsHotkey) + ",\n";
    j += "  \"clipboardHotkey\": " + EscapeJson(clipboardHotkey) + ",\n";
    j += "  \"clipExcludeExes\": " + FormatStrList(clipExcludeExes) + ",\n";
    j += "  \"monitorIndex\": " + std::to_string(monitorIndex) + ",\n";
    j += "  \"offsetX\": " + std::to_string(offsetX) + ",\n";
    j += "  \"theme\": " + EscapeJson(theme) + ",\n";
    j += std::string("  \"uiSounds\": ") + JsonBool(uiSounds) + ",\n";
    j += std::string("  \"idleClock\": ") + JsonBool(idleClock) + ",\n";
    j += std::string("  \"clock24h\": ") + JsonBool(clock24h) + ",\n";
    j += "  \"focusWorkMin\": " + std::to_string(focusWorkMin) + ",\n";
    j += "  \"focusBreakMin\": " + std::to_string(focusBreakMin) + ",\n";
    j += "  \"focusLongMin\": " + std::to_string(focusLongMin) + ",\n";
    j += "  \"notifPreview\": " + std::to_string(notifPreview) + ",\n";
    j += "  \"mediaStaleMin\": " + std::to_string(mediaStaleMin) + ",\n";
    j += std::string("  \"notifListen\": ") + JsonBool(notifListen) + ",\n";
    j += "  \"searchFolders\": " + FormatStrList(searchFolders) + ",\n";
    j += "  \"webPrefixes\": " + FormatStrList(webPrefixes) + ",\n";
    j += "  \"launcherRecent\": " + FormatStrList(launcherRecent) + ",\n";
    j += "  \"launcherPins\": " + FormatStrList(launcherPins) + ",\n";
    j += "  \"notifRules\": " + FormatStrList(notifRules) + ",\n";
    j += std::string("  \"updateCheck\": ") + JsonBool(updateCheck) + ",\n";
    j += "  \"lastUpdateDay\": " + std::to_string(lastUpdateDay) + ",\n";
    j += "  \"updateSeen\": " + EscapeJson(updateSeen) + ",\n";
    j += std::string("  \"trayIcon\": ") + JsonBool(trayIcon) + "\n}\n";

    std::string tmpTemplate = path + ".tmp.XXXXXX";
    const int fd = ::mkstemp(tmpTemplate.data());
    if (fd < 0) return false;
    (void)::fchmod(fd, 0600);

    bool ok = WriteAll(fd, j.data(), j.size());
    if (ok && ::fsync(fd) != 0) ok = false;
    if (::close(fd) != 0) ok = false;
    if (!ok) {
        ::unlink(tmpTemplate.c_str());
        return false;
    }
    if (::rename(tmpTemplate.c_str(), path.c_str()) != 0) {
        ::unlink(tmpTemplate.c_str());
        return false;
    }
    return true;
}

}  // namespace mydock::linux_app
