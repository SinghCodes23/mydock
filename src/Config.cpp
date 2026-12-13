#include "Config.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <utility>

namespace mydock {
namespace {

// ---------------------------------------------------------------- tiny JSON
struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;

    const JVal* Get(const char* key) const {
        if (t != Obj) return nullptr;
        for (auto& kv : o)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

class Parser {
public:
    Parser(const std::string& s) : p_(s.data()), e_(s.data() + s.size()) {}
    bool Parse(JVal& out) {
        if (!Value(out, 0)) return false;
        Ws();
        return p_ == e_;
    }

private:
    const char* p_;
    const char* e_;

    void Ws() {
        while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r' || *p_ == '\n')) ++p_;
    }
    bool Lit(const char* w) {
        size_t n = strlen(w);
        if (size_t(e_ - p_) < n || strncmp(p_, w, n) != 0) return false;
        p_ += n;
        return true;
    }
    static void AppendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F));
        }
    }
    bool Hex4(unsigned& v) {
        if (e_ - p_ < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p_++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool String(std::string& out) {
        if (p_ >= e_ || *p_ != '"') return false;
        ++p_;
        while (p_ < e_ && *p_ != '"') {
            char c = *p_++;
            if (c != '\\') { out += c; continue; }
            if (p_ >= e_) return false;
            char x = *p_++;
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
                    unsigned cp;
                    if (!Hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00 && e_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
                        p_ += 2;
                        unsigned lo;
                        if (!Hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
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
    bool Value(JVal& v, int depth) {
        if (depth > 16) return false;
        Ws();
        if (p_ >= e_) return false;
        char c = *p_;
        if (c == '{') {
            ++p_;
            v.t = JVal::Obj;
            Ws();
            if (p_ < e_ && *p_ == '}') { ++p_; return true; }
            for (;;) {
                Ws();
                std::string k;
                if (!String(k)) return false;
                Ws();
                if (p_ >= e_ || *p_++ != ':') return false;
                JVal child;
                if (!Value(child, depth + 1)) return false;
                v.o.emplace_back(std::move(k), std::move(child));
                Ws();
                if (p_ >= e_) return false;
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == '}') { ++p_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            v.t = JVal::Arr;
            Ws();
            if (p_ < e_ && *p_ == ']') { ++p_; return true; }
            for (;;) {
                JVal child;
                if (!Value(child, depth + 1)) return false;
                v.a.push_back(std::move(child));
                Ws();
                if (p_ >= e_) return false;
                if (*p_ == ',') { ++p_; continue; }
                if (*p_ == ']') { ++p_; return true; }
                return false;
            }
        }
        if (c == '"') { v.t = JVal::Str; return String(v.s); }
        if (Lit("true")) { v.t = JVal::Bool; v.b = true; return true; }
        if (Lit("false")) { v.t = JVal::Bool; v.b = false; return true; }
        if (Lit("null")) { v.t = JVal::Null; return true; }
        char* end = nullptr;
        double d = strtod(p_, &end);
        if (end == p_ || end > e_) return false;
        v.t = JVal::Num;
        v.n = d;
        p_ = end;
        return true;
    }
};

// ------------------------------------------------------------- conversions
std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

// ------------------------------------------------------------ JSON writing
std::string Esc(const std::wstring& w) {
    std::string in = ToUtf8(w), out = "\"";
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out += char(c);
        }
    }
    return out + "\"";
}
const char* B(bool v) { return v ? "true" : "false"; }
std::string StrList(const std::vector<std::wstring>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) { if (i) s += ", "; s += Esc(v[i]); }
    return s + "]";
}

// ------------------------------------------------------------- field readers
void ReadBool(const JVal& root, const char* k, bool& dst) {
    if (auto* v = root.Get(k); v && v->t == JVal::Bool) dst = v->b;
}
void ReadInt(const JVal& root, const char* k, int& dst, int lo, int hi) {
    if (auto* v = root.Get(k); v && v->t == JVal::Num)
        dst = (int)std::clamp(v->n, (double)lo, (double)hi);
}
void ReadStr(const JVal& root, const char* k, std::wstring& dst) {
    if (auto* v = root.Get(k); v && v->t == JVal::Str && !v->s.empty()) dst = FromUtf8(v->s);
}
void ReadExeList(const JVal& root, const char* k, std::vector<std::wstring>& dst) {
    auto* v = root.Get(k);
    if (!v || v->t != JVal::Arr) return;
    dst.clear();
    for (auto& e : v->a)
        if (e.t == JVal::Str && !e.s.empty()) dst.push_back(Lower(FromUtf8(e.s)));
}

void ReadStrList(const JVal& root, const char* k, std::vector<std::wstring>& dst) {  // keeps the case (paths, app ids)
    auto* v = root.Get(k);
    if (!v || v->t != JVal::Arr) return;
    dst.clear();
    for (auto& e : v->a)
        if (e.t == JVal::Str && !e.s.empty()) dst.push_back(FromUtf8(e.s));
}

}  // namespace

// ------------------------------------------------------------------- Config
Config::Config() {
    browserExes = {L"chrome.exe", L"msedge.exe", L"brave.exe", L"firefox.exe", L"zen.exe", L"opera.exe", L"opera_gx.exe", L"vivaldi.exe",
                   L"arc.exe", L"comet.exe", L"dia.exe", L"chromium.exe", L"thorium.exe", L"waterfox.exe", L"librewolf.exe", L"floorp.exe",
                   L"duckduckgo.exe", L"iron.exe", L"yandex.exe", L"maxthon.exe"};
    mediaExes = {L"vlc.exe", L"mpv.exe", L"wmplayer.exe", L"potplayermini64.exe",
                 L"potplayermini.exe", L"mpc-hc64.exe", L"mpc-hc.exe", L"mpc-be64.exe",
                 L"video.ui.exe", L"spotify.exe"};
    clipExcludeExes = {L"keepass.exe", L"keepassxc.exe", L"1password.exe", L"bitwarden.exe", L"lastpass.exe",
                       L"dashlane.exe", L"enpass.exe", L"nordpass.exe", L"roboform.exe"};
    slides = {{L"clipboard", true}, {L"music", true}, {L"controls", true}, {L"clock", true}};
}

std::vector<std::wstring> Config::EnabledSlides() const {
    std::vector<std::wstring> r;
    for (auto& s : slides)
        if (s.enabled) r.push_back(s.id);
    return r;
}

std::wstring Config::Path() {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) dir = p;
    CoTaskMemFree(p);
    return dir + L"\\mydock\\config.json";
}

bool Config::Load() {
    std::wstring path = Path();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
            return Save();  // first run
        return false;
    }
    LARGE_INTEGER sz{};
    std::string text;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart < (1 << 20)) {
        text.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        if (!ReadFile(h, text.data(), (DWORD)text.size(), &got, nullptr)) text.clear();
        text.resize(got);
    }
    CloseHandle(h);
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF)
        text.erase(0, 3);

    JVal root;
    if (!Parser(text).Parse(root) || root.t != JVal::Obj) return false;

    Config c;  // defaults, then overlay
    ReadBool(root, "expandOnHover", c.expandOnHover);
    ReadInt(root, "hoverDelayMs", c.hoverDelayMs, 100, 500);
    ReadBool(root, "browserClickThrough", c.browserClickThrough);
    ReadBool(root, "gameDormantMode", c.gameDormantMode);
    {   // a saved list from an older version must not hide browsers added since: keep the saved ones and add the new defaults
        const std::vector<std::wstring> defaults = c.browserExes;
        ReadExeList(root, "browserExes", c.browserExes);
        for (const auto& d : defaults)
            if (std::find(c.browserExes.begin(), c.browserExes.end(), d) == c.browserExes.end()) c.browserExes.push_back(d);
    }
    ReadExeList(root, "mediaExes", c.mediaExes);
    ReadExeList(root, "gameExes", c.gameExes);
    ReadBool(root, "showLyricsOnMinimizedDock", c.showLyricsOnMinimizedDock);
    ReadInt(root, "autoCleanAfterDrops", c.autoCleanAfterDrops, 0, 20);
    if (auto* old = root.Get("autoCleanDockAfterDrag"); old && old->t == JVal::Bool && !root.Get("autoCleanAfterDrops"))
        c.autoCleanAfterDrops = old->b ? 3 : 0;  // migrate the old on/off switch
    ReadBool(root, "showTimerOnMinimizedDock", c.showTimerOnMinimizedDock);
    ReadStr(root, "launcherHotkey", c.launcherHotkey);
    ReadStr(root, "micMuteHotkey", c.micMuteHotkey);
    ReadStr(root, "clipboardHotkey", c.clipboardHotkey);
    ReadStr(root, "hideHotkey", c.hideHotkey);
    ReadStr(root, "lyricsHotkey", c.lyricsHotkey);
    ReadExeList(root, "clipExcludeExes", c.clipExcludeExes);
    ReadExeList(root, "notifRules", c.notifRules);
    ReadStrList(root, "searchFolders", c.searchFolders);
    ReadStrList(root, "webPrefixes", c.webPrefixes);
    // launcherLearn / launcherRecent live in memory only: what you open and type is never written to disk
    ReadStrList(root, "launcherPins", c.launcherPins);
    if (c.launcherPins.size() > 12) c.launcherPins.resize(12);
    ReadBool(root, "notifListen", c.notifListen);
    ReadInt(root, "mediaStaleMin", c.mediaStaleMin, 0, 720);
    ReadInt(root, "notifPreview", c.notifPreview, 0, 2);
    ReadBool(root, "phoneLinkQuiet", c.phoneLinkQuiet);
    ReadInt(root, "focusWorkMin", c.focusWorkMin, 1, 180);
    ReadInt(root, "focusBreakMin", c.focusBreakMin, 1, 60);
    ReadInt(root, "focusLongMin", c.focusLongMin, 1, 120);
    ReadInt(root, "monitorIndex", c.monitorIndex, 0, 15);
    ReadInt(root, "offsetX", c.offsetX, -4000, 4000);
    ReadStr(root, "theme", c.theme);
    ReadBool(root, "uiSounds", c.uiSounds);
    ReadBool(root, "idleClock", c.idleClock);
    ReadBool(root, "clock24h", c.clock24h);
    ReadBool(root, "trayIcon", c.trayIcon);
    ReadBool(root, "gameBoost", c.gameBoost);
    ReadBool(root, "updateCheck", c.updateCheck);
    ReadInt(root, "lastUpdateDay", c.lastUpdateDay, 0, 1000000);
    ReadStr(root, "updateSeen", c.updateSeen);

    if (auto* sl = root.Get("slides"); sl && sl->t == JVal::Arr) {
        std::vector<SlideEntry> out;
        for (auto& e : sl->a) {
            auto* id = e.Get("id");
            if (!id || id->t != JVal::Str) continue;
            SlideEntry se;
            se.id = FromUtf8(id->s);
            if (auto* en = e.Get("enabled"); en && en->t == JVal::Bool) se.enabled = en->b;
            bool dup = std::any_of(out.begin(), out.end(), [&](auto& x) { return x.id == se.id; });
            if (!dup) out.push_back(std::move(se));
        }
        // The clipboard slide lives left of everything else; older config files get it inserted at the front.
        if (std::none_of(out.begin(), out.end(), [&](auto& x) { return x.id == L"clipboard"; }))
            out.insert(out.begin(), SlideEntry{L"clipboard", true});
        // Any other slide missing from the file is appended so new slides appear after upgrades.
        for (auto& d : c.slides)
            if (std::none_of(out.begin(), out.end(), [&](auto& x) { return x.id == d.id; }))
                out.push_back(d);
        out.erase(std::remove_if(out.begin(), out.end(), [](const SlideEntry& x) { return x.id == L"launcher"; }), out.end());  // the launcher is no slide any more: it opens from the corner icon / Alt+Space
        c.slides = std::move(out);
    }
    *this = std::move(c);
    return true;
}

bool Config::Save() const {
    std::wstring path = Path();
    std::wstring dir = path.substr(0, path.find_last_of(L'\\'));
    CreateDirectoryW(dir.c_str(), nullptr);

    std::string j = "{\n";
    j += std::string("  \"expandOnHover\": ") + B(expandOnHover) + ",\n";
    j += "  \"hoverDelayMs\": " + std::to_string(hoverDelayMs) + ",\n";
    j += std::string("  \"browserClickThrough\": ") + B(browserClickThrough) + ",\n";
    j += std::string("  \"gameDormantMode\": ") + B(gameDormantMode) + ",\n";
    j += "  \"browserExes\": " + StrList(browserExes) + ",\n";
    j += "  \"mediaExes\": " + StrList(mediaExes) + ",\n";
    j += "  \"gameExes\": " + StrList(gameExes) + ",\n";
    j += "  \"slides\": [";
    for (size_t i = 0; i < slides.size(); ++i) {
        if (i) j += ", ";
        j += "{\"id\": " + Esc(slides[i].id) + ", \"enabled\": " + B(slides[i].enabled) + "}";
    }
    j += "],\n";
    j += std::string("  \"showLyricsOnMinimizedDock\": ") + B(showLyricsOnMinimizedDock) + ",\n";
    j += "  \"autoCleanAfterDrops\": " + std::to_string(autoCleanAfterDrops) + ",\n";
    j += std::string("  \"showTimerOnMinimizedDock\": ") + B(showTimerOnMinimizedDock) + ",\n";
    j += "  \"launcherHotkey\": " + Esc(launcherHotkey) + ",\n";
    j += "  \"micMuteHotkey\": " + Esc(micMuteHotkey) + ",\n";
    j += "  \"clipboardHotkey\": " + Esc(clipboardHotkey) + ",\n";
    j += "  \"hideHotkey\": " + Esc(hideHotkey) + ",\n";
    j += "  \"lyricsHotkey\": " + Esc(lyricsHotkey) + ",\n";
    j += "  \"clipExcludeExes\": " + StrList(clipExcludeExes) + ",\n";
    j += "  \"notifRules\": " + StrList(notifRules) + ",\n";
    j += "  \"searchFolders\": " + StrList(searchFolders) + ",\n";
    j += "  \"webPrefixes\": " + StrList(webPrefixes) + ",\n";
    j += "  \"launcherPins\": " + StrList(launcherPins) + ",\n";
    j += "  \"focusWorkMin\": " + std::to_string(focusWorkMin) + ",\n";
    j += "  \"focusBreakMin\": " + std::to_string(focusBreakMin) + ",\n";
    j += "  \"focusLongMin\": " + std::to_string(focusLongMin) + ",\n";
    j += "  \"notifPreview\": " + std::to_string(notifPreview) + ",\n";
    j += "  \"mediaStaleMin\": " + std::to_string(mediaStaleMin) + ",\n";
    j += std::string("  \"phoneLinkQuiet\": ") + (phoneLinkQuiet ? "true" : "false") + ",\n";
    j += std::string("  \"notifListen\": ") + (notifListen ? "true" : "false") + ",\n";
    j += "  \"monitorIndex\": " + std::to_string(monitorIndex) + ",\n";
    j += "  \"offsetX\": " + std::to_string(offsetX) + ",\n";
    j += "  \"theme\": " + Esc(theme) + ",\n";
    j += std::string("  \"idleClock\": ") + B(idleClock) + ",\n";
    j += std::string("  \"clock24h\": ") + B(clock24h) + ",\n";
    j += std::string("  \"trayIcon\": ") + B(trayIcon) + ",\n";
    j += std::string("  \"gameBoost\": ") + B(gameBoost) + ",\n";
    j += std::string("  \"updateCheck\": ") + B(updateCheck) + ",\n";
    j += "  \"lastUpdateDay\": " + std::to_string(lastUpdateDay) + ",\n";
    j += "  \"updateSeen\": " + Esc(updateSeen) + ",\n";
    j += std::string("  \"uiSounds\": ") + B(uiSounds) + "\n}\n";

    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    bool ok = WriteFile(h, j.data(), (DWORD)j.size(), &wr, nullptr) && wr == j.size();
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

}  // namespace mydock

namespace mydock {
std::vector<std::wstring> Config::EffectiveSearchFolders() const {
    if (!searchFolders.empty()) return searchFolders;
    std::vector<std::wstring> r;
    for (const KNOWNFOLDERID* id : {&FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads, &FOLDERID_Pictures, &FOLDERID_Videos, &FOLDERID_Music}) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &p)) && p) { r.push_back(p); CoTaskMemFree(p); }
    }
    return r;
}
}  // namespace mydock
