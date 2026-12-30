#include "core/LauncherCore.hpp"

#include "core/LyricsParser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace fs = std::filesystem;

namespace mydock::linux_app {
namespace {

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string Trim(std::string_view sv) {
    size_t a = 0;
    size_t b = sv.size();
    while (a < b && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

int NameScore1(std::string_view name, std::string_view q) {
    if (q.empty() || name.empty()) return 0;
    if (name == q) return 1000;
    if (name.starts_with(q)) return 900 - static_cast<int>(std::min<size_t>(name.size() - q.size(), 100));

    size_t pos = 0;
    while ((pos = name.find(' ', pos)) != std::string_view::npos) {
        ++pos;
        if (name.substr(pos).starts_with(q)) {
            return 720 - static_cast<int>(std::min<size_t>(pos, 100));
        }
    }

    const size_t sub = name.find(q);
    if (sub != std::string_view::npos) {
        return 520 - static_cast<int>(std::min<size_t>(sub, 100));
    }

    if (q.size() >= 2) {
        size_t qi = 0;
        bool wordStart = true;
        for (size_t i = 0; i < name.size() && qi < q.size(); ++i) {
            if (wordStart && name[i] == q[qi]) ++qi;
            wordStart = (name[i] == ' ' || name[i] == '-' || name[i] == '.' || name[i] == '_');
        }
        if (qi == q.size()) return 460;
    }

    if (q.size() >= 3) {
        size_t qi = 0;
        for (size_t i = 0; i < name.size() && qi < q.size(); ++i) {
            if (name[i] == q[qi]) ++qi;
        }
        if (qi == q.size()) return 200;
    }
    return 0;
}

int EditDist(std::string_view a, std::string_view b, int maxd) {
    const int n = static_cast<int>(a.size());
    const int m = static_cast<int>(b.size());
    if (std::abs(n - m) > maxd) return maxd + 1;
    std::vector<int> p2(static_cast<size_t>(m + 1));
    std::vector<int> p1(static_cast<size_t>(m + 1));
    std::vector<int> cur(static_cast<size_t>(m + 1));
    for (int j = 0; j <= m; ++j) p1[static_cast<size_t>(j)] = j;

    for (int i = 1; i <= n; ++i) {
        cur[0] = i;
        int rowMin = cur[0];
        for (int j = 1; j <= m; ++j) {
            const size_t ju = static_cast<size_t>(j);
            const int cost = (a[static_cast<size_t>(i - 1)] == b[ju - 1]) ? 0 : 1;
            cur[ju] = std::min({p1[ju] + 1, cur[ju - 1] + 1, p1[ju - 1] + cost});
            if (i > 1 && j > 1 &&
                a[static_cast<size_t>(i - 1)] == b[ju - 2] &&
                a[static_cast<size_t>(i - 2)] == b[ju - 1]) {
                cur[ju] = std::min(cur[ju], p2[ju - 2] + 1);
            }
            rowMin = std::min(rowMin, cur[ju]);
        }
        if (rowMin > maxd) return maxd + 1;
        p2 = p1;
        p1 = cur;
    }
    return p1[static_cast<size_t>(m)];
}

std::string_view AliasFor(std::string_view q) {
    struct Pair { const char* k; const char* v; };
    static constexpr Pair kAliases[] = {
        {"vs", "visual studio"},
        {"vsc", "visual studio code"},
        {"code", "visual studio code"},
        {"term", "terminal"},
        {"ff", "firefox"},
        {"gc", "chrome"},
        {"calc", "calculator"},
        {"wa", "whatsapp"},
        {"tg", "telegram"},
        {"yt", "youtube"},
    };
    for (const auto& p : kAliases) {
        if (q == p.k) return p.v;
    }
    return {};
}

int TypoScore(std::string_view name, std::string_view q) {
    if (q.size() < 6) return 0;
    const int maxd = (q.size() >= 9) ? 2 : 1;
    int best = 0;
    size_t pos = 0;
    while (pos < name.size()) {
        size_t end = name.find_first_of(" -._", pos);
        if (end == std::string_view::npos) end = name.size();
        if (end > pos) {
            const std::string_view word = name.substr(pos, end - pos);
            int d = EditDist(word, q, maxd);
            if (word.size() > q.size() && q.size() >= 7) {
                d = std::min(d, EditDist(word.substr(0, q.size()), q, maxd));
            }
            if (d <= maxd) best = std::max(best, 280 - d * 40);
        }
        pos = end + 1;
    }
    return best;
}

// Arithmetic expression parser (UTF-8 × / ÷ normalized before parsing).
std::string NormalizeOps(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (i + 1 < s.size() &&
            static_cast<unsigned char>(s[i]) == 0xC3u &&
            static_cast<unsigned char>(s[i + 1]) == 0x97u) {
            out += '*';
            i += 2;
        } else if (i + 1 < s.size() &&
                   static_cast<unsigned char>(s[i]) == 0xC3u &&
                   static_cast<unsigned char>(s[i + 1]) == 0xB7u) {
            out += '/';
            i += 2;
        } else {
            out += s[i++];
        }
    }
    return out;
}

struct CalcParser {
    const std::string& s;
    size_t p = 0;
    bool ok = true;

    explicit CalcParser(const std::string& str) : s(str) {}

    void Ws() {
        while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    }

    double Expr() {
        double v = Term();
        for (;;) {
            Ws();
            if (p < s.size() && (s[p] == '+' || s[p] == '-')) {
                const char op = s[p++];
                const double r = Term();
                v = (op == '+') ? (v + r) : (v - r);
            } else {
                return v;
            }
        }
    }

    double Term() {
        double v = Power();
        for (;;) {
            Ws();
            if (p < s.size() && (s[p] == '*' || s[p] == '/')) {
                const char op = s[p++];
                const double r = Power();
                if (op == '/') {
                    if (r == 0.0) {
                        ok = false;
                        return 0.0;
                    }
                    v /= r;
                } else {
                    v *= r;
                }
            } else {
                return v;
            }
        }
    }

    double Power() {
        const double b = Unary();
        Ws();
        if (p < s.size() && s[p] == '^') {
            ++p;
            return std::pow(b, Power());
        }
        return b;
    }

    double Unary() {
        Ws();
        if (p < s.size() && s[p] == '-') {
            ++p;
            return -Unary();
        }
        if (p < s.size() && s[p] == '+') {
            ++p;
            return Unary();
        }
        return Atom();
    }

    double Atom() {
        Ws();
        if (p < s.size() && s[p] == '(') {
            ++p;
            const double v = Expr();
            Ws();
            if (p < s.size() && s[p] == ')') ++p;
            else ok = false;
            return v;
        }
        const size_t start = p;
        while (p < s.size() && (std::isdigit(static_cast<unsigned char>(s[p])) || s[p] == '.' || s[p] == ',')) {
            ++p;
        }
        if (p == start) {
            ok = false;
            return 0.0;
        }
        std::string num;
        num.reserve(p - start);
        for (size_t i = start; i < p; ++i) {
            if (s[i] != ',') num += s[i];
        }
        char* end = nullptr;
        double v = std::strtod(num.c_str(), &end);
        if (end != num.c_str() + num.size()) {
            ok = false;
            return 0.0;
        }
        Ws();
        if (p < s.size() && s[p] == '%') {
            ++p;
            v /= 100.0;
        }
        return v;
    }
};

std::string FormatNum(double v) {
    if (!std::isfinite(v)) return {};
    if (std::fabs(v) < 1e-12) v = 0.0;
    char buf[64];
    if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) {
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(v));
    } else {
        std::snprintf(buf, sizeof(buf), "%.6g", v);
    }
    return buf;
}

struct Unit {
    const char* names;
    int cat;
    double toBase;
};

constexpr Unit kUnits[] = {
    {"mm millimeter millimeters", 0, 0.001},
    {"cm centimeter centimeters", 0, 0.01},
    {"m meter meters metre metres", 0, 1.0},
    {"km kilometer kilometers kilometre kilometres", 0, 1000.0},
    {"in inch inches", 0, 0.0254},
    {"ft foot feet", 0, 0.3048},
    {"yd yard yards", 0, 0.9144},
    {"mi mile miles", 0, 1609.344},
    {"mg milligram milligrams", 1, 1e-6},
    {"g gram grams", 1, 0.001},
    {"kg kilogram kilograms kilo kilos", 1, 1.0},
    {"oz ounce ounces", 1, 0.028349523},
    {"lb lbs pound pounds", 1, 0.45359237},
    {"ml milliliter milliliters", 2, 0.001},
    {"l liter liters litre litres", 2, 1.0},
    {"gal gallon gallons", 2, 3.785411784},
    {"cup cups", 2, 0.2365882365},
    {"floz", 2, 0.0295735296},
    {"kmh kph", 3, 1.0 / 3.6},
    {"mph", 3, 0.44704},
    {"ms", 3, 1.0},
    {"kn knot knots", 3, 0.514444},
    {"b byte bytes", 4, 1.0},
    {"kb", 4, 1024.0},
    {"mb", 4, 1048576.0},
    {"gb", 4, 1073741824.0},
    {"tb", 4, 1099511627776.0},
    {"c celsius", 5, 0.0},
    {"f fahrenheit", 6, 0.0},
    {"k kelvin", 7, 0.0},
};

const Unit* FindUnit(std::string_view name) {
    if (name.empty()) return nullptr;
    for (const auto& u : kUnits) {
        const char* s = u.names;
        while (*s) {
            const char* e = s;
            while (*e && *e != ' ') ++e;
            if (static_cast<size_t>(e - s) == name.size() && std::memcmp(s, name.data(), name.size()) == 0) {
                return &u;
            }
            s = *e ? e + 1 : e;
        }
    }
    return nullptr;
}

bool ConvertUnit(double v, const Unit& a, const Unit& b, double& out) {
    const bool tempA = a.cat >= 5;
    const bool tempB = b.cat >= 5;
    if (tempA != tempB) return false;
    if (tempA) {
        const double c = (a.cat == 5) ? v : (a.cat == 6) ? (v - 32.0) * 5.0 / 9.0 : (v - 273.15);
        out = (b.cat == 5) ? c : (b.cat == 6) ? (c * 9.0 / 5.0 + 32.0) : (c + 273.15);
        return true;
    }
    if (a.cat != b.cat) return false;
    out = v * a.toBase / b.toBase;
    return true;
}

std::string StripDegree(std::string s) {
    // Strip UTF-8 degree sign "\xC2\xB0" at start or end if present.
    s = Trim(s);
    if (s.size() >= 2 &&
        static_cast<unsigned char>(s[0]) == 0xC2u &&
        static_cast<unsigned char>(s[1]) == 0xB0u) {
        s.erase(0, 2);
    }
    if (s.size() >= 2 &&
        static_cast<unsigned char>(s[s.size() - 2]) == 0xC2u &&
        static_cast<unsigned char>(s[s.size() - 1]) == 0xB0u) {
        s.resize(s.size() - 2);
    }
    return Trim(s);
}

int64_t ParseDurationMs(std::string_view t) {
    int64_t total = 0;
    int64_t cur = 0;
    bool have = false;
    for (unsigned char c : t) {
        if (std::isdigit(c)) {
            cur = cur * 10 + (c - '0');
            have = true;
            if (cur > 100000) return 0;
        } else if (c == 'h' || c == 'm' || c == 's') {
            if (!have) return 0;
            const int64_t mul = (c == 'h') ? 3600000LL : (c == 'm') ? 60000LL : 1000LL;
            total += cur * mul;
            cur = 0;
            have = false;
        } else if (std::isspace(c)) {
            continue;
        } else {
            return 0;
        }
    }
    if (have) total += cur * 60000LL;
    return total;
}

struct CmdDef {
    const char* words;
    int cmd;
    const char* title;
    const char* sub;
};

constexpr CmdDef kCommands[] = {
    {"play pause resume", kCmdPlayPause, "Play / Pause", "Music"},
    {"next skip", kCmdNext, "Next track", "Music"},
    {"previous prev back", kCmdPrev, "Previous track", "Music"},
    {"mic microphone mute", kCmdMuteMic, "Mute / unmute microphone", "Microphone"},
    {"dnd silence quiet", kCmdDnd, "Do Not Disturb", "Notifications"},
    {"lyrics", kCmdLyrics, "Lyrics on / off", "Music"},
    {"hide", kCmdHide, "Hide the notch", "mydock"},
    {"timer countdown", kCmdTimer, "Timer", "Open timer"},
    {"stopwatch", kCmdStopwatch, "Stopwatch", "Start counting up"},
    {"focus pomodoro", kCmdFocus, "Focus session", "25 minutes, then a break"},
    {"lock", kCmdLock, "Lock", "System"},
    {"sleep suspend", kCmdSleep, "Sleep", "System"},
    {"restart reboot", kCmdRestart, "Restart", "System"},
    {"shutdown poweroff", kCmdShutdown, "Shut down", "System"},
};

void ParseDesktopFile(const fs::path& filePath, std::vector<DesktopApp>& out,
                      std::unordered_set<std::string>& seenIds) {
    const std::string idKey = ToLowerAscii(filePath.filename().string());
    if (seenIds.count(idKey)) return;

    std::ifstream in(filePath);
    if (!in) return;

    bool inDesktopEntry = false;
    bool noDisplay = false;
    bool hidden = false;
    std::string type;
    DesktopApp app;
    app.desktopFile = filePath.string();

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            if (inDesktopEntry) break;  // stop at next section ([Desktop Action ...])
            inDesktopEntry = (trimmed == "[Desktop Entry]");
            continue;
        }
        if (!inDesktopEntry) continue;
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = Trim(std::string_view(trimmed).substr(0, eq));
        const std::string val = Trim(std::string_view(trimmed).substr(eq + 1));

        if (key == "Type") type = val;
        else if (key == "Name") app.name = val;
        else if (key == "Exec") app.exec = LauncherCore::StripExecFieldCodes(val);
        else if (key == "Icon") app.icon = val;
        else if (key == "Keywords") app.keywords = val;
        else if (key == "Terminal") app.terminal = (ToLowerAscii(val) == "true");
        else if (key == "NoDisplay") noDisplay = (ToLowerAscii(val) == "true");
        else if (key == "Hidden") hidden = (ToLowerAscii(val) == "true");
    }

    if (noDisplay || hidden) return;
    if (!type.empty() && type != "Application") return;
    if (app.name.empty() || app.exec.empty()) return;

    seenIds.insert(idKey);
    out.push_back(std::move(app));
}

void AppendPowerItems(std::vector<LItem>& out) {
    struct PowerDef { int cmd; const char* title; const char* tag; };
    static constexpr PowerDef kPower[] = {
        {kCmdLock, "Lock", "Power"},
        {kCmdSleep, "Sleep", "Power"},
        {kCmdRestart, "Restart", "Power"},
        {kCmdShutdown, "Shut down", "Power"},
    };
    for (const auto& p : kPower) {
        LItem item;
        item.kind = LKind::Power;
        item.cmd = p.cmd;
        item.title = p.title;
        item.sub = "System";
        item.tag = p.tag;
        out.push_back(std::move(item));
    }
}

std::string HostLabel(std::string_view url) {
    size_t a = url.find("://");
    a = (a == std::string_view::npos) ? 0 : (a + 3);
    const size_t b = url.find('/', a);
    return std::string(url.substr(a, (b == std::string_view::npos) ? std::string_view::npos : (b - a)));
}

bool SkipFileDirName(std::string_view lower) {
    static constexpr std::string_view kSkip[] = {
        "node_modules", ".git", ".svn", ".hg", "__pycache__",
        ".cache", ".gradle", ".local", ".venv", "venv", "target", "build",
    };
    for (std::string_view s : kSkip) {
        if (lower == s) return true;
    }
    return false;
}

int FileExtBonus(std::string_view lowerName) {
    const size_t dot = lowerName.rfind('.');
    if (dot == std::string_view::npos) return 0;
    const std::string_view ext = lowerName.substr(dot + 1);
    for (std::string_view d : {"pdf", "docx", "doc", "pptx", "xlsx", "txt", "md", "epub",
                               "png", "jpg", "jpeg", "mp4", "mkv", "mp3", "zip", "csv"}) {
        if (ext == d) return 60;
    }
    for (std::string_view d : {"tmp", "log", "dat", "cache", "pyc", "obj", "o", "so", "a", "bak"}) {
        if (ext == d) return -120;
    }
    return 0;
}

int FileNameScore(std::string_view lowerName, std::string_view q) {
    if (lowerName == q) return 1000;
    if (lowerName.starts_with(q)) {
        return 900 - static_cast<int>(std::min<size_t>(lowerName.size() - q.size(), 100));
    }
    size_t pos = 0;
    while ((pos = lowerName.find_first_of(" _-.", pos)) != std::string_view::npos) {
        ++pos;
        if (lowerName.substr(pos).starts_with(q)) {
            return 720 - static_cast<int>(std::min<size_t>(pos, 100));
        }
    }
    const size_t sub = lowerName.find(q);
    return (sub != std::string_view::npos)
               ? (520 - static_cast<int>(std::min<size_t>(sub, 100)))
               : 0;
}

}  // namespace

int FuzzyScore(std::string_view candidate, std::string_view query) {
    const std::string name = ToLowerAscii(Trim(candidate));
    const std::string q = ToLowerAscii(Trim(query));
    if (q.empty() || name.empty()) return 0;

    int best = NameScore1(name, q);
    if (const std::string_view alias = AliasFor(q); !alias.empty()) {
        best = std::max(best, NameScore1(name, alias) - 20);
    }

    if (q.find(' ') != std::string::npos) {
        int sum = 0;
        int count = 0;
        bool allMatch = true;
        size_t pos = 0;
        while (pos < q.size()) {
            size_t end = q.find(' ', pos);
            if (end == std::string::npos) end = q.size();
            if (end > pos) {
                const std::string_view token = std::string_view(q).substr(pos, end - pos);
                int s = NameScore1(name, token);
                if (!s) s = TypoScore(name, token);
                if (!s) {
                    allMatch = false;
                    break;
                }
                sum += s;
                ++count;
            }
            pos = end + 1;
        }
        if (allMatch && count > 0) {
            best = std::max(best, std::min(700, sum / count - 30));
        }
    }

    if (!best) best = TypoScore(name, q);
    return best;
}

bool EvalCalcOrUnit(std::string_view query, std::string& result, std::string& pretty) {
    const std::string orig = Trim(query);
    const std::string q = ToLowerAscii(orig);
    if (q.empty()) return false;

    // Percentage of value: e.g. "15% of 200"
    {
        const size_t ofPos = q.find("% of ");
        if (ofPos != std::string::npos && ofPos > 0) {
            const std::string pctStr = Trim(std::string_view(q).substr(0, ofPos));
            const std::string baseStr = Trim(std::string_view(q).substr(ofPos + 5));
            char* e1 = nullptr;
            char* e2 = nullptr;
            const double pct = std::strtod(pctStr.c_str(), &e1);
            const double base = std::strtod(baseStr.c_str(), &e2);
            if (e1 == pctStr.c_str() + pctStr.size() && e2 == baseStr.c_str() + baseStr.size()) {
                result = FormatNum(base * pct / 100.0);
                if (!result.empty()) {
                    pretty = FormatNum(pct) + "% of " + FormatNum(base) + " = " + result;
                    return true;
                }
            }
        }
    }

    // Unit conversion: "<number> <unit> in|to|into|as <unit>"
    {
        size_t i = 0;
        if (i < q.size() && (q[i] == '-' || q[i] == '+')) ++i;
        bool hasDigit = false;
        while (i < q.size() && (std::isdigit(static_cast<unsigned char>(q[i])) || q[i] == '.')) {
            if (std::isdigit(static_cast<unsigned char>(q[i]))) hasDigit = true;
            ++i;
        }
        if (hasDigit && i < q.size()) {
            const std::string numStr = q.substr(0, i);
            char* end = nullptr;
            const double val = std::strtod(numStr.c_str(), &end);
            if (end == numStr.c_str() + numStr.size()) {
                const std::string rest = Trim(std::string_view(q).substr(i));
                size_t cut = std::string::npos;
                size_t glue = 0;
                for (const char* kw : {" to ", " in ", " into ", " as "}) {
                    const size_t f = rest.find(kw);
                    if (f != std::string::npos && f < cut) {
                        cut = f;
                        glue = std::strlen(kw);
                    }
                }
                if (cut != std::string::npos) {
                    const std::string fromStr = StripDegree(rest.substr(0, cut));
                    const std::string toStr = StripDegree(rest.substr(cut + glue));
                    const Unit* ua = FindUnit(fromStr);
                    const Unit* ub = FindUnit(toStr);
                    double out = 0.0;
                    if (ua && ub && ConvertUnit(val, *ua, *ub, out)) {
                        result = FormatNum(out);
                        if (!result.empty()) {
                            pretty = FormatNum(val) + " " + fromStr + " = " + result + " " + toStr;
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Arithmetic expression
    const std::string norm = NormalizeOps(q);
    bool digit = false;
    bool op = false;
    for (char c : norm) {
        if (std::isdigit(static_cast<unsigned char>(c))) digit = true;
        else if (std::strchr("+-*/^()%", c) != nullptr) op = true;
        else if (c != '.' && c != ',' && !std::isspace(static_cast<unsigned char>(c))) return false;
    }
    if (!digit || !op) return false;

    CalcParser parser(norm);
    const double val = parser.Expr();
    parser.Ws();
    if (!parser.ok || parser.p != norm.size()) return false;
    result = FormatNum(val);
    if (result.empty()) return false;
    pretty = orig + " =";
    return true;
}

LauncherCore::LauncherCore() {
    webPrefixes_ = {
        {"g", "Google", "https://www.google.com/search?q={q}"},
        {"yt", "YouTube", "https://www.youtube.com/results?search_query={q}"},
        {"gh", "GitHub", "https://github.com/search?q={q}"},
        {"w", "Wikipedia", "https://en.wikipedia.org/w/index.php?search={q}"},
        {"so", "Stack Overflow", "https://stackoverflow.com/search?q={q}"},
        {"maps", "Google Maps", "https://www.google.com/maps/search/{q}"},
        {"tr", "Google Translate", "https://translate.google.com/?sl=auto&tl=en&text={q}"},
        {"ddg", "DuckDuckGo", "https://duckduckgo.com/?q={q}"},
        {"r", "Reddit", "https://www.reddit.com/search/?q={q}"},
        {"a", "Amazon", "https://www.amazon.com/s?k={q}"},
    };
}

std::string LauncherCore::StripExecFieldCodes(std::string_view exec) {
    std::string out;
    out.reserve(exec.size());
    bool inSpace = false;

    for (size_t i = 0; i < exec.size(); ++i) {
        const char c = exec[i];
        if (c == '%' && i + 1 < exec.size()) {
            const char next = exec[i + 1];
            if (next == '%') {
                out.push_back('%');
                inSpace = false;
                ++i;
                continue;
            }
            if (std::strchr("fFuUdDnNickvm", next) != nullptr) {
                ++i;
                continue;
            }
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!out.empty() && !inSpace) {
                out.push_back(' ');
                inSpace = true;
            }
        } else {
            out.push_back(c);
            inSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void LauncherCore::ScanDesktopEntries(const std::vector<std::string>& extraDirs) {
    apps_.clear();
    std::vector<std::string> dirs;
    auto pushUniqueDir = [&](const std::string& d) {
        if (d.empty()) return;
        if (std::find(dirs.begin(), dirs.end(), d) == dirs.end()) {
            dirs.push_back(d);
        }
    };

    for (const auto& d : extraDirs) pushUniqueDir(d);

    const char* home = std::getenv("HOME");
    if (const char* xdgDataHome = std::getenv("XDG_DATA_HOME"); xdgDataHome && *xdgDataHome) {
        pushUniqueDir(std::string(xdgDataHome) + "/applications");
    } else if (home && *home) {
        pushUniqueDir(std::string(home) + "/.local/share/applications");
    }

    std::string dataDirs = "/usr/local/share:/usr/share";
    if (const char* envDirs = std::getenv("XDG_DATA_DIRS"); envDirs && *envDirs) {
        dataDirs = envDirs;
    }
    size_t pos = 0;
    while (pos <= dataDirs.size()) {
        size_t colon = dataDirs.find(':', pos);
        if (colon == std::string::npos) colon = dataDirs.size();
        if (colon > pos) {
            pushUniqueDir(dataDirs.substr(pos, colon - pos) + "/applications");
        }
        pos = colon + 1;
    }

    if (home && *home) {
        pushUniqueDir(std::string(home) + "/.local/share/flatpak/exports/share/applications");
    }
    pushUniqueDir("/var/lib/flatpak/exports/share/applications");
    pushUniqueDir("/var/lib/snapd/desktop/applications");

    std::unordered_set<std::string> seenIds;
    for (const auto& dir : dirs) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec) || ec) continue;
        for (const auto& entry : fs::recursive_directory_iterator(
                 dir, fs::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            std::error_code fEc;
            if (!entry.is_regular_file(fEc) || fEc) continue;
            if (entry.path().extension() != ".desktop") continue;
            ParseDesktopFile(entry.path(), apps_, seenIds);
        }
    }

    std::sort(apps_.begin(), apps_.end(), [](const DesktopApp& a, const DesktopApp& b) {
        return ToLowerAscii(a.name) < ToLowerAscii(b.name);
    });
}

std::vector<std::string> LauncherCore::DefaultSearchFolders() {
    std::vector<std::string> out;
    const char* home = std::getenv("HOME");
    if (!home || !*home) return out;
    const fs::path base(home);
    for (const char* sub : {"Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"}) {
        std::error_code ec;
        const fs::path p = base / sub;
        if (fs::is_directory(p, ec) && !ec) {
            out.push_back(p.string());
        }
    }
    return out;
}

void LauncherCore::ScanFiles(const std::vector<std::string>& folders,
                             size_t maxEntries,
                             int maxDepth,
                             const std::atomic<bool>* cancel) {
    if (maxEntries == 0 || maxDepth < 0) {
        std::lock_guard<std::mutex> lock(fileMtx_);
        files_.clear();
        return;
    }

    std::vector<std::string> roots = folders.empty() ? DefaultSearchFolders() : folders;
    std::vector<IndexedFile> collected;
    std::deque<std::pair<fs::path, int>> queue;
    std::unordered_set<std::string> seenRoots;
    for (const auto& r : roots) {
        if (r.empty()) continue;
        std::string norm = fs::path(r).lexically_normal().string();
        while (norm.size() > 1 && norm.back() == '/') norm.pop_back();
        std::error_code ec;
        if (!fs::is_directory(norm, ec) || ec) continue;
        if (seenRoots.insert(norm).second) {
            queue.emplace_back(fs::path(norm), 0);
        }
    }

    while (!queue.empty() && collected.size() < maxEntries) {
        if (cancel && cancel->load()) return;
        const auto [dir, depth] = queue.front();
        queue.pop_front();

        std::error_code ec;
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        const fs::directory_iterator end;
        for (; it != end && collected.size() < maxEntries; it.increment(ec)) {
            if (ec) break;
            if (cancel && cancel->load()) return;
            const fs::path p = it->path();
            const std::string name = p.filename().string();
            if (name.empty() || name[0] == '.') continue;

            std::error_code symEc;
            if (it->is_symlink(symEc) || symEc) continue;

            std::error_code dirEc;
            const bool isDir = it->is_directory(dirEc);
            if (dirEc) continue;
            const std::string lower = ToLowerAscii(name);
            if (isDir && SkipFileDirName(lower)) continue;

            IndexedFile rec;
            rec.name = name;
            rec.lowerName = lower;
            rec.path = p.string();
            rec.parent = p.parent_path().filename().string();
            rec.isDir = isDir;
            collected.push_back(std::move(rec));

            if (isDir && depth < maxDepth) {
                queue.emplace_back(p, depth + 1);
            }
        }
    }

    if (cancel && cancel->load()) return;
    std::lock_guard<std::mutex> lock(fileMtx_);
    files_.swap(collected);
}

size_t LauncherCore::IndexedFileCount() const {
    std::lock_guard<std::mutex> lock(fileMtx_);
    return files_.size();
}

void LauncherCore::SetWebPrefixes(const std::vector<std::string>& custom) {
    for (const auto& entry : custom) {
        const size_t eq = entry.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        if (entry.find("{q}", eq + 1) == std::string::npos) continue;
        const std::string key = ToLowerAscii(Trim(std::string_view(entry).substr(0, eq)));
        const std::string url = Trim(std::string_view(entry).substr(eq + 1));
        if (key.empty() || url.empty()) continue;

        WebPrefix wp{key, HostLabel(url), url};
        auto it = std::find_if(webPrefixes_.begin(), webPrefixes_.end(),
                               [&](const WebPrefix& p) { return p.key == key; });
        if (it != webPrefixes_.end()) *it = std::move(wp);
        else webPrefixes_.push_back(std::move(wp));
    }
}

std::vector<LItem> LauncherCore::DefaultItems(const std::vector<std::string>& recent,
                                              const std::vector<std::string>& pins) const {
    std::vector<LItem> out;
    std::unordered_set<std::string> added;

    auto pushAppTarget = [&](const std::string& target, const char* tag) {
        for (const auto& app : apps_) {
            if (app.exec == target || app.desktopFile == target || ToLowerAscii(app.name) == ToLowerAscii(target)) {
                if (!added.insert(app.desktopFile).second) return;
                LItem item;
                item.kind = LKind::App;
                item.title = app.name;
                item.sub = tag;
                item.target = app.exec;
                item.icon = app.icon;
                item.tag = tag;
                item.terminal = app.terminal;
                out.push_back(std::move(item));
                return;
            }
        }
    };

    for (const auto& p : pins) pushAppTarget(p, "Pinned");
    for (const auto& r : recent) pushAppTarget(r, "Recent");
    AppendPowerItems(out);
    return out;
}

std::vector<LItem> LauncherCore::Search(std::string_view query,
                                        const std::vector<std::string>& recent,
                                        const std::vector<std::string>& pins,
                                        size_t maxResults) const {
    std::vector<LItem> out;
    if (maxResults == 0) return out;

    const std::string qs = Trim(query);
    if (qs.empty()) {
        out = DefaultItems(recent, pins);
        if (out.size() > maxResults) out.resize(maxResults);
        return out;
    }

    const std::string q = ToLowerAscii(qs);

    // Web prefix shortcut: "g cats", "yt lofi"
    if (const size_t sp = qs.find(' '); sp != std::string::npos) {
        const std::string key = ToLowerAscii(std::string_view(qs).substr(0, sp));
        const std::string rest = Trim(std::string_view(qs).substr(sp + 1));
        for (const auto& wp : webPrefixes_) {
            if (wp.key != key) continue;
            LItem item;
            item.kind = LKind::Web;
            item.title = rest.empty() ? ("Search " + wp.label + "...") : ("Search " + wp.label + " for " + rest);
            item.sub = wp.label;
            item.tag = "Web";
            std::string url = wp.url;
            const std::string enc = UrlEncode(rest);
            const size_t at = url.find("{q}");
            if (at != std::string::npos) url.replace(at, 3, enc);
            item.target = std::move(url);
            item.score = 6000;
            out.push_back(std::move(item));
            break;
        }
    }

    // Calculator / unit conversion
    std::string calcRes;
    std::string calcPretty;
    if (EvalCalcOrUnit(qs, calcRes, calcPretty)) {
        LItem item;
        item.kind = LKind::Calc;
        item.title = calcRes;
        item.sub = calcPretty;
        item.target = calcRes;
        item.tag = "Calc";
        item.score = 5000;
        out.push_back(std::move(item));
    }

    // Typed timer command with argument: "timer 10", "timer 1h30", "timer 90s"
    if (const size_t sp = q.find(' '); sp != std::string::npos) {
        const std::string head = q.substr(0, sp);
        const std::string tail = Trim(std::string_view(q).substr(sp + 1));
        if (head == "timer" || head == "countdown") {
            const int64_t ms = ParseDurationMs(tail);
            if (ms > 0) {
                LItem item;
                item.kind = LKind::Command;
                item.cmd = kCmdTimer;
                item.title = "Timer";
                item.num = static_cast<double>(ms);
                const int64_t mins = ms / 60000LL;
                const int64_t secs = (ms / 1000LL) % 60LL;
                char buf[48];
                if (mins >= 60) {
                    std::snprintf(buf, sizeof(buf), "Start %lldh %02lldm timer",
                                  static_cast<long long>(mins / 60),
                                  static_cast<long long>(mins % 60));
                } else if (secs > 0) {
                    std::snprintf(buf, sizeof(buf), "Start %lldm %02llds timer",
                                  static_cast<long long>(mins),
                                  static_cast<long long>(secs));
                } else {
                    std::snprintf(buf, sizeof(buf), "Start %lld min timer",
                                  static_cast<long long>(mins));
                }
                item.sub = buf;
                item.tag = "Command";
                item.score = 4800;
                out.push_back(std::move(item));
            }
        }
    }

    // Built-in commands & power actions
    if (q.size() >= 2) {
        for (const auto& cmd : kCommands) {
            int best = FuzzyScore(cmd.title, q);
            std::string_view words = cmd.words;
            size_t pos = 0;
            while (pos < words.size()) {
                size_t end = words.find(' ', pos);
                if (end == std::string_view::npos) end = words.size();
                if (end > pos) best = std::max(best, FuzzyScore(words.substr(pos, end - pos), q));
                pos = end + 1;
            }
            if (best >= 700) {
                LItem item;
                item.kind = (cmd.cmd >= kCmdLock) ? LKind::Power : LKind::Command;
                item.cmd = cmd.cmd;
                item.title = cmd.title;
                item.sub = cmd.sub;
                item.tag = (cmd.cmd >= kCmdLock) ? "Power" : "Command";
                item.score = 1500 + best / 2;
                out.push_back(std::move(item));
            }
        }
    }

    // Applications from .desktop entries
    for (const auto& app : apps_) {
        int sc = FuzzyScore(app.name, q);
        if (!app.keywords.empty()) {
            const int kw = FuzzyScore(app.keywords, q);
            if (kw >= 500) sc = std::max(sc, kw - 120);
        }
        if (sc <= 0) continue;

        for (size_t i = 0; i < pins.size(); ++i) {
            if (pins[i] == app.exec || pins[i] == app.desktopFile || ToLowerAscii(pins[i]) == ToLowerAscii(app.name)) {
                sc += 300;
                break;
            }
        }
        for (size_t r = 0; r < recent.size() && r < 30; ++r) {
            if (recent[r] == app.exec || recent[r] == app.desktopFile || ToLowerAscii(recent[r]) == ToLowerAscii(app.name)) {
                sc += std::max(260 - static_cast<int>(r) * 18, 40);
                break;
            }
        }

        LItem item;
        item.kind = LKind::App;
        item.title = app.name;
        item.sub = app.desktopFile;
        item.target = app.exec;
        item.icon = app.icon;
        item.tag = "App";
        item.terminal = app.terminal;
        item.score = 2000 + sc;
        out.push_back(std::move(item));
    }

    // Drop weak typo/subsequence app matches when a solid app match exists.
    const bool hasSolidApp = std::any_of(out.begin(), out.end(), [](const LItem& item) {
        return item.kind == LKind::App && (item.score - 2000) >= 400;
    });
    if (hasSolidApp) {
        out.erase(std::remove_if(out.begin(), out.end(), [](const LItem& item) {
            return item.kind == LKind::App && (item.score - 2000) < 400;
        }), out.end());
    }

    // Indexed files & folders from user searchFolders (or default XDG user dirs)
    if (q.size() >= 2) {
        std::vector<std::string_view> tokens;
        size_t pos = 0;
        while (pos < q.size()) {
            size_t end = q.find(' ', pos);
            if (end == std::string::npos) end = q.size();
            if (end > pos) tokens.emplace_back(std::string_view(q).substr(pos, end - pos));
            pos = end + 1;
        }
        if (!tokens.empty()) {
            struct FileCand {
                int score = 0;
                IndexedFile file;
            };
            std::vector<FileCand> cands;
            const size_t keep = maxResults * 2;
            {
                std::lock_guard<std::mutex> lock(fileMtx_);
                for (const auto& f : files_) {
                    bool allMatch = true;
                    for (std::string_view tok : tokens) {
                        if (f.lowerName.find(tok) == std::string::npos) {
                            allMatch = false;
                            break;
                        }
                    }
                    if (!allMatch) continue;
                    int sc = (tokens.size() == 1)
                                 ? FileNameScore(f.lowerName, q)
                                 : (480 + FileNameScore(f.lowerName, tokens[0]) / 10);
                    if (sc <= 0) continue;
                    sc += FileExtBonus(f.lowerName) - (f.isDir ? 25 : 0);
                    if (sc <= 0) continue;
                    if (cands.size() < keep) {
                        cands.push_back({sc, f});
                        if (cands.size() == keep) {
                            std::sort(cands.begin(), cands.end(),
                                      [](const FileCand& a, const FileCand& b) { return a.score > b.score; });
                        }
                    } else if (sc > cands.back().score) {
                        cands.back() = {sc, f};
                        std::sort(cands.begin(), cands.end(),
                                  [](const FileCand& a, const FileCand& b) { return a.score > b.score; });
                    }
                }
            }
            if (cands.size() < keep) {
                std::sort(cands.begin(), cands.end(),
                          [](const FileCand& a, const FileCand& b) { return a.score > b.score; });
            }
            size_t addedFiles = 0;
            for (const auto& c : cands) {
                std::error_code ec;
                if (!fs::exists(c.file.path, ec) || ec) continue;
                LItem item;
                item.kind = LKind::File;
                item.title = c.file.name;
                item.sub = c.file.parent;
                item.target = c.file.path;
                item.tag = c.file.isDir ? "Folder" : "File";
                item.score = 1000 + c.score;
                out.push_back(std::move(item));
                if (++addedFiles >= maxResults) break;
            }
        }
    }

    // Web search fallback when slots remain.
    LItem webFallback;
    webFallback.kind = LKind::Web;
    webFallback.title = "Search the web for " + qs;
    webFallback.sub = "Google";
    webFallback.target = "https://www.google.com/search?q=" + UrlEncode(qs);
    webFallback.tag = "Web";
    webFallback.score = 4;
    out.push_back(std::move(webFallback));

    std::sort(out.begin(), out.end(), [](const LItem& a, const LItem& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.title < b.title;
    });
    if (out.size() > maxResults) out.resize(maxResults);
    return out;
}

}  // namespace mydock::linux_app
