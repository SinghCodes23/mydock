#include "Launcher.h"
#include "Answers.h"
#include "Currency.h"

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <wrl/client.h>

namespace mydock {

using Microsoft::WRL::ComPtr;

namespace {

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// ---- fuzzy score of a lower-case name against a lower-case query (0 = no match) -------------------------------------
static int NameScore1(const std::wstring& name, const std::wstring& q) {
    if (q.empty() || name.empty()) return 0;
    if (name == q) return 1000;
    if (name.compare(0, q.size(), q) == 0) return 900 - (int)std::min<size_t>(name.size() - q.size(), 100);
    size_t pos = 0;  // start of any later word
    while ((pos = name.find(L' ', pos)) != std::wstring::npos) {
        ++pos;
        if (name.compare(pos, q.size(), q) == 0) return 720 - (int)std::min<size_t>(pos, 100);
    }
    const size_t sub = name.find(q);
    if (sub != std::wstring::npos) return 520 - (int)std::min<size_t>(sub, 100);
    if (q.size() >= 2) {  // initials: "vsc" -> Visual Studio Code
        size_t qi = 0;
        bool wordStart = true;
        for (size_t i = 0; i < name.size() && qi < q.size(); ++i) {
            if (wordStart && name[i] == q[qi]) ++qi;
            wordStart = name[i] == L' ' || name[i] == L'-' || name[i] == L'.';
        }
        if (qi == q.size()) return 460;
    }
    if (q.size() >= 3) {  // letters in order
        size_t qi = 0;
        for (size_t i = 0; i < name.size() && qi < q.size(); ++i)
            if (name[i] == q[qi]) ++qi;
        if (qi == q.size()) return 200;
    }
    return 0;
}

// Damerau-Levenshtein distance, early-out above `maxd` (names are short, so this stays cheap).
static int EditDist(const std::wstring& a, const std::wstring& b, int maxd) {
    const int n = (int)a.size(), m = (int)b.size();
    if (std::abs(n - m) > maxd) return maxd + 1;
    std::vector<int> p2(m + 1), p1(m + 1), cur(m + 1);
    for (int j = 0; j <= m; ++j) p1[j] = j;
    for (int i = 1; i <= n; ++i) {
        cur[0] = i;
        int rowMin = cur[0];
        for (int j = 1; j <= m; ++j) {
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            cur[j] = std::min({p1[j] + 1, cur[j - 1] + 1, p1[j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) cur[j] = std::min(cur[j], p2[j - 2] + 1);  // swapped letters
            rowMin = std::min(rowMin, cur[j]);
        }
        if (rowMin > maxd) return maxd + 1;
        p2 = p1;
        p1 = cur;
    }
    return p1[m];
}

// Short forms people type -> what they mean.
static const wchar_t* Alias(const std::wstring& q) {
    static const struct { const wchar_t* k; const wchar_t* v; } t[] = {
        {L"vs", L"visual studio"}, {L"vsc", L"visual studio code"}, {L"code", L"visual studio code"}, {L"cmd", L"command prompt"},
        {L"ps", L"powershell"}, {L"term", L"terminal"}, {L"ff", L"firefox"}, {L"gc", L"chrome"}, {L"edge", L"microsoft edge"},
        {L"ppt", L"powerpoint"}, {L"xl", L"excel"}, {L"calc", L"calculator"}, {L"snip", L"snipping tool"}, {L"ctrl", L"control panel"},
        {L"task", L"task manager"}, {L"reg", L"registry editor"}, {L"wa", L"whatsapp"}, {L"tg", L"telegram"}, {L"yt", L"youtube"},
    };
    for (const auto& e : t) if (q == e.k) return e.v;
    return nullptr;
}

// A word of the name close to the query word (one slip for 4+ letters, two for 8+): "chorme" -> Chrome, "spotfy" -> Spotify.
static int TypoScore(const std::wstring& name, const std::wstring& q) {
    if (q.size() < 6) return 0;  // short words ("study") never turn into a near miss ("Studio")
    const int maxd = q.size() >= 9 ? 2 : 1;
    int best = 0;
    size_t pos = 0;
    while (pos < name.size()) {
        size_t e = name.find_first_of(L" -._", pos);
        if (e == std::wstring::npos) e = name.size();
        if (e > pos) {
            const std::wstring w = name.substr(pos, e - pos);
            int d = EditDist(w, q, maxd);
            if (w.size() > q.size() && q.size() >= 7) d = std::min(d, EditDist(w.substr(0, q.size()), q, maxd));  // typed the start of a longer word
            if (d <= maxd) best = std::max(best, 280 - d * 40);
        }
        pos = e + 1;
    }
    return best;
}

// Every space-separated word of the query must match somewhere in the name, in any order: "code visual" finds Visual Studio Code.
int NameScore(const std::wstring& name, const std::wstring& q) {
    if (q.empty() || name.empty()) return 0;
    int s = NameScore1(name, q);
    if (const wchar_t* a = Alias(q)) s = std::max(s, NameScore1(name, a) - 20);
    if (q.find(L' ') != std::wstring::npos) {
        int sum = 0, n = 0;
        bool all = true;
        size_t pos = 0;
        while (pos < q.size()) {
            size_t e = q.find(L' ', pos);
            if (e == std::wstring::npos) e = q.size();
            if (e > pos) {
                int t = NameScore1(name, q.substr(pos, e - pos));
                if (!t) t = TypoScore(name, q.substr(pos, e - pos));
                if (!t) { all = false; break; }
                sum += t;
                ++n;
            }
            pos = e + 1;
        }
        if (all && n) s = std::max(s, std::min(700, sum / n - 30));
    }
    if (!s) s = TypoScore(name, q);
    return s;
}

// ---- calculator ---------------------------------------------------------------------------------------------------
struct Parser {
    const std::wstring& s;
    size_t p = 0;
    bool ok = true;
    explicit Parser(const std::wstring& str) : s(str) {}
    void Ws() { while (p < s.size() && iswspace(s[p])) ++p; }
    double Expr() {
        double v = Term();
        for (;;) {
            Ws();
            if (p < s.size() && (s[p] == L'+' || s[p] == L'-')) {
                const wchar_t op = s[p++];
                const double r = Term();
                v = op == L'+' ? v + r : v - r;
            } else return v;
        }
    }
    double Term() {
        double v = Power();
        for (;;) {
            Ws();
            if (p < s.size() && (s[p] == L'*' || s[p] == L'/' || s[p] == 0x00D7 || s[p] == 0x00F7)) {
                const wchar_t op = s[p++];
                const double r = Power();
                if (op == L'/' || op == 0x00F7) { if (r == 0) { ok = false; return 0; } v /= r; } else v *= r;
            } else return v;
        }
    }
    double Power() {
        double b = Unary();
        Ws();
        if (p < s.size() && s[p] == L'^') { ++p; return std::pow(b, Power()); }
        return b;
    }
    double Unary() {
        Ws();
        if (p < s.size() && s[p] == L'-') { ++p; return -Unary(); }
        if (p < s.size() && s[p] == L'+') { ++p; return Unary(); }
        return Atom();
    }
    double Atom() {
        Ws();
        if (p < s.size() && s[p] == L'(') {
            ++p;
            const double v = Expr();
            Ws();
            if (p < s.size() && s[p] == L')') ++p; else ok = false;
            return v;
        }
        const size_t st = p;
        while (p < s.size() && (iswdigit(s[p]) || s[p] == L'.' || s[p] == L',')) ++p;
        if (p == st) { ok = false; return 0; }
        std::wstring n;
        for (size_t i = st; i < p; ++i) if (s[i] != L',') n += s[i];
        double v = _wtof(n.c_str());
        Ws();
        if (p < s.size() && s[p] == L'%') { ++p; v /= 100.0; }
        return v;
    }
};

std::wstring Num(double v) {
    if (!std::isfinite(v)) return L"";
    wchar_t b[48];
    if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) swprintf_s(b, L"%.0f", v);
    else swprintf_s(b, L"%.6g", v);
    return b;
}

struct Unit { const wchar_t* names; int cat; double toBase; };  // names: space separated, lower case
const Unit kUnits[] = {
    {L"mm millimeter millimeters", 0, 0.001}, {L"cm centimeter centimeters", 0, 0.01}, {L"m meter meters metre metres", 0, 1.0},
    {L"km kilometer kilometers kilometre kilometres", 0, 1000.0}, {L"in inch inches", 0, 0.0254}, {L"ft foot feet", 0, 0.3048},
    {L"yd yard yards", 0, 0.9144}, {L"mi mile miles", 0, 1609.344},
    {L"mg milligram milligrams", 1, 1e-6}, {L"g gram grams", 1, 0.001}, {L"kg kilogram kilograms kilo kilos", 1, 1.0},
    {L"oz ounce ounces", 1, 0.028349523}, {L"lb lbs pound pounds", 1, 0.45359237},
    {L"ml milliliter milliliters", 2, 0.001}, {L"l liter liters litre litres", 2, 1.0}, {L"gal gallon gallons", 2, 3.785411784},
    {L"cup cups", 2, 0.2365882365}, {L"floz", 2, 0.0295735296},
    {L"kmh kph", 3, 1.0 / 3.6}, {L"mph", 3, 0.44704}, {L"ms", 3, 1.0}, {L"kn knot knots", 3, 0.514444},
    {L"b byte bytes", 4, 1.0}, {L"kb", 4, 1024.0}, {L"mb", 4, 1048576.0}, {L"gb", 4, 1073741824.0}, {L"tb", 4, 1099511627776.0},
    {L"c celsius", 5, 0}, {L"f fahrenheit", 6, 0}, {L"k kelvin", 7, 0},
};

const Unit* FindUnit(const std::wstring& n) {
    for (const Unit& u : kUnits) {
        const wchar_t* s = u.names;
        while (*s) {
            const wchar_t* e = s;
            while (*e && *e != L' ') ++e;
            if ((size_t)(e - s) == n.size() && std::wcsncmp(s, n.c_str(), n.size()) == 0) return &u;
            s = *e ? e + 1 : e;
        }
    }
    return nullptr;
}

bool Convert(double v, const Unit& a, const Unit& b, double& out) {
    const bool ta = a.cat >= 5, tb = b.cat >= 5;
    if (ta != tb) return false;
    if (ta) {
        double c = a.cat == 5 ? v : a.cat == 6 ? (v - 32.0) * 5.0 / 9.0 : v - 273.15;
        out = b.cat == 5 ? c : b.cat == 6 ? c * 9.0 / 5.0 + 32.0 : c + 273.15;
        return true;
    }
    if (a.cat != b.cat) return false;
    out = v * a.toBase / b.toBase;
    return true;
}

}  // namespace

bool LauncherCalc(const std::wstring& qin, std::wstring& result, std::wstring& pretty, bool partial) {
    const std::wstring q = Lower(Trim(qin));
    if (q.empty()) return false;
    // units: "<number> <unit> in|to <unit>"
    {
        size_t i = 0;
        while (i < q.size() && (iswdigit(q[i]) || q[i] == L'.' || q[i] == L'-')) ++i;
        if (i > 0 && i < q.size()) {
            const double v = _wtof(q.substr(0, i).c_str());
            std::wstring rest = Trim(q.substr(i)), from, to;
            size_t cut = std::wstring::npos, glue = 0;
            for (const wchar_t* kw : {L" to ", L" in ", L" into ", L" as "}) {
                const size_t f = rest.find(kw);
                if (f != std::wstring::npos && f < cut) { cut = f; glue = wcslen(kw); }
            }
            if (cut != std::wstring::npos) {
                from = Trim(rest.substr(0, cut));
                to = Trim(rest.substr(cut + glue));
                if (!from.empty() && from.back() == L'°') from.pop_back();
                const Unit *ua = FindUnit(from), *ub = FindUnit(to);
                double out = 0;
                if (ua && ub && Convert(v, *ua, *ub, out)) {
                    result = Num(out);
                    if (result.empty()) return false;
                    pretty = Num(v) + L" " + from + L" = " + result + L" " + to;
                    return true;
                }
            }
        }
    }
    // arithmetic: needs a digit and an operator or bracket (a bare number is not worth a result)
    bool digit = false, op = false;
    for (wchar_t c : q) {
        if (iswdigit(c)) digit = true;
        else if (wcschr(L"+-*/^()%×÷", c)) op = true;
        else if (c != L'.' && c != L',' && !iswspace(c)) return false;
    }
    if (!digit || (!op && !partial)) return false;
    Parser ps(q);
    const double v = ps.Expr();
    ps.Ws();
    if (!ps.ok || ps.p != q.size()) return false;
    result = Num(v);
    if (result.empty()) return false;
    pretty = qin + L" =";
    return true;
}

// ---- index --------------------------------------------------------------------------------------------------------
void Launcher::StartIndex(HWND hwnd, UINT msg) {
    if (busy_.exchange(true)) return;
    if (th_.joinable()) th_.join();
    th_ = std::thread([this, hwnd, msg] { Run(hwnd, msg); });
}

void Launcher::Stop() {
    if (th_.joinable()) th_.join();
}

void Launcher::Run(HWND hwnd, UINT msg) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto idx = std::make_shared<Index>();
    {   // every app Windows lists in Start: desktop apps and Store apps alike
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder)))) {
            ComPtr<IEnumShellItems> en;
            if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&en)))) {
                ComPtr<IShellItem> it;
                ULONG got = 0;
                while (en->Next(1, &it, &got) == S_OK && got == 1) {
                    PWSTR name = nullptr, parse = nullptr;
                    if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) && SUCCEEDED(it->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &parse)) &&
                        name && parse && *name) {
                        Entry e;
                        e.name = name;
                        e.lname = Lower(e.name);
                        e.target = std::wstring(L"shell:AppsFolder\\") + parse;
                        idx->apps.push_back(std::move(e));
                    }
                    if (name) CoTaskMemFree(name);
                    if (parse) CoTaskMemFree(parse);
                    it.Reset();
                }
            }
        }
    }
    {   // recent files and folders (the shortcuts Windows keeps), newest first
        PWSTR dir = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &dir)) && dir) {
            struct F { std::wstring path, name; FILETIME t; };
            std::vector<F> list;
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((std::wstring(dir) + L"\\*.lnk").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    std::wstring n = fd.cFileName;
                    if (n.size() > 4) n.resize(n.size() - 4);
                    list.push_back({std::wstring(dir) + L"\\" + fd.cFileName, n, fd.ftLastWriteTime});
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(list.begin(), list.end(), [](const F& a, const F& b) { return CompareFileTime(&a.t, &b.t) > 0; });
            for (size_t i = 0; i < list.size() && i < 80; ++i) {
                Entry e;
                e.name = list[i].name;
                e.lname = Lower(e.name);
                e.target = list[i].path;
                e.recentFile = true;
                idx->files.push_back(std::move(e));
            }
            CoTaskMemFree(dir);
        }
    }
    {
        std::lock_guard<std::mutex> g(mtx_);
        idx_ = idx;
    }
    indexedAt_ = GetTickCount64();
    ready_ = true;
    busy_ = false;
    if (SUCCEEDED(co)) CoUninitialize();
    if (hwnd) PostMessageW(hwnd, msg, 0, 0);
}

bool Launcher::AppFor(const std::wstring& target, LItem& out) const {
    std::shared_ptr<const Index> idx;
    {
        std::lock_guard<std::mutex> g(mtx_);
        idx = idx_;
    }
    if (!idx) return false;
    for (const Entry& e : idx->apps) {
        if (e.target == target) {
            out = LItem{};
            out.kind = LKind::App;
            out.title = e.name;
            out.sub = L"App";
            out.target = e.target;
            return true;
        }
    }
    return false;
}

void Launcher::PowerItems(std::vector<LItem>& out) {
    struct P { int cmd; const wchar_t* t; bool confirm; };
    const P ps[] = {{kCmdLock, L"Lock", false}, {kCmdSleep, L"Sleep", false}, {kCmdRestart, L"Restart", true}, {kCmdShutdown, L"Shut down", true}};
    for (const P& p : ps) {
        LItem it;
        it.kind = LKind::Power;
        it.cmd = p.cmd;
        it.title = p.t;
        it.confirm = p.confirm;
        out.push_back(std::move(it));
    }
}

namespace {

struct Kw { const wchar_t* words; int cmd; const wchar_t* title; const wchar_t* sub; bool confirm; };
const Kw kCommands[] = {
    {L"play pause resume", kCmdPlayPause, L"Play / Pause", L"Music", false},
    {L"next skip", kCmdNext, L"Next track", L"Music", false},
    {L"previous prev back", kCmdPrev, L"Previous track", L"Music", false},
    {L"mute unmute", kCmdMuteApp, L"Mute / unmute music", L"Music volume", false},
    {L"mic microphone", kCmdMuteMic, L"Mute / unmute microphone", L"Microphone", false},
    {L"dnd silence", kCmdDnd, L"Do Not Disturb", L"Notifications", false},
    {L"lyrics", kCmdLyrics, L"Lyrics on / off", L"Music", false},
    {L"hide", kCmdHide, L"Hide the notch", L"mydock", false},
    {L"calc calculator", kCmdCalc, L"Calculator", L"Open Windows Calculator", false},
    {L"stopwatch", kCmdStopwatch, L"Stopwatch", L"Start counting up", false},
    {L"focus pomodoro", kCmdFocus, L"Focus session", L"25 minutes, then a break", false},
    {L"lock", kCmdLock, L"Lock", L"Windows", false},
    {L"sleep", kCmdSleep, L"Sleep", L"Windows", false},
    {L"restart reboot", kCmdRestart, L"Restart", L"Windows", true},
    {L"shut down shutdown power off poweroff", kCmdShutdown, L"Shut down", L"Windows", true},
    {L"sign out signout log off logoff logout", kCmdSignOut, L"Sign out", L"Windows", true},
    {L"wifi wi-fi wireless", kCmdRadioWifi, L"Turn Wi-Fi on / off", L"Wi-Fi", false},
    {L"bluetooth", kCmdRadioBt, L"Turn Bluetooth on / off", L"Bluetooth", false},
};

// Windows settings pages and tools. `words` are alternatives separated by '|' (phrases are fine).
struct SettingKw { const wchar_t* words; const wchar_t* title; const wchar_t* target; };
const SettingKw kSettings[] = {
    {L"wifi|wi-fi|wireless|network|internet", L"Wi-Fi settings", L"ms-settings:network-wifi"},
    {L"bluetooth|devices|pair", L"Bluetooth & devices", L"ms-settings:bluetooth"},
    {L"display|screen|resolution|brightness|scaling|monitor", L"Display & brightness", L"ms-settings:display"},
    {L"night light|nightlight|blue light", L"Night light", L"ms-settings:nightlight"},
    {L"sound|audio|speaker|output|input", L"Sound", L"ms-settings:sound"},
    {L"battery|battery saver|charge", L"Battery", L"ms-settings:batterysaver"},
    {L"power|sleep|power & sleep|screen timeout", L"Power & sleep", L"ms-settings:powersleep"},
    {L"storage|disk space|storage sense", L"Storage", L"ms-settings:storagesense"},
    {L"installed apps|apps|uninstall|programs", L"Installed apps", L"ms-settings:appsfeatures"},
    {L"default apps|default browser", L"Default apps", L"ms-settings:defaultapps"},
    {L"startup apps|startup|autostart", L"Startup apps", L"ms-settings:startupapps"},
    {L"windows update|update|updates", L"Windows Update", L"ms-settings:windowsupdate"},
    {L"wallpaper|background|personalization|theme", L"Personalization", L"ms-settings:personalization-background"},
    {L"dark mode|colors|colours|accent", L"Colors & dark mode", L"ms-settings:colors"},
    {L"taskbar", L"Taskbar", L"ms-settings:taskbar"},
    {L"notifications|notification settings", L"Notification settings", L"ms-settings:notifications"},
    {L"focus assist|do not disturb settings", L"Focus", L"ms-settings:quiethours"},
    {L"vpn", L"VPN", L"ms-settings:network-vpn"},
    {L"airplane|flight mode", L"Airplane mode", L"ms-settings:network-airplanemode"},
    {L"hotspot|mobile hotspot|tethering", L"Mobile hotspot", L"ms-settings:network-mobilehotspot"},
    {L"printers|printer|scanner", L"Printers & scanners", L"ms-settings:printers"},
    {L"mouse|cursor|pointer", L"Mouse", L"ms-settings:mousetouchpad"},
    {L"touchpad|trackpad", L"Touchpad", L"ms-settings:devices-touchpad"},
    {L"keyboard|typing|autocorrect", L"Typing", L"ms-settings:typing"},
    {L"language|region|keyboard language", L"Language & region", L"ms-settings:regionlanguage"},
    {L"date|time|timezone|time zone|clock settings", L"Date & time", L"ms-settings:dateandtime"},
    {L"privacy", L"Privacy & security", L"ms-settings:privacy"},
    {L"camera privacy|webcam", L"Camera privacy", L"ms-settings:privacy-webcam"},
    {L"microphone privacy", L"Microphone privacy", L"ms-settings:privacy-microphone"},
    {L"about|specs|device name|rename pc|system info", L"About this PC", L"ms-settings:about"},
    {L"accounts|account|sign-in|your info", L"Your account", L"ms-settings:yourinfo"},
    {L"game mode|gaming|game bar", L"Game mode", L"ms-settings:gaming-gamemode"},
    {L"accessibility|ease of access|magnifier|narrator", L"Accessibility", L"ms-settings:easeofaccess"},
    {L"device manager|drivers", L"Device Manager", L"devmgmt.msc"},
    {L"disk management|partitions|partition", L"Disk Management", L"diskmgmt.msc"},
    {L"services", L"Services", L"services.msc"},
    {L"control panel", L"Control Panel", L"control.exe"},
    {L"power options|power plan|choose a power plan|change power plan|high performance|balanced|power saver", L"Choose a power plan", L"powercfg.cpl"},
    {L"uninstall a program|uninstall|programs and features|remove program|remove app", L"Uninstall a program", L"appwiz.cpl"},
    {L"network connections|change adapter settings|adapter|ethernet", L"Network connections", L"ncpa.cpl"},
    {L"system properties|advanced system settings|environment variables|computer name|performance options", L"System properties", L"sysdm.cpl"},
    {L"sound control panel|playback devices|recording devices|manage audio devices", L"Sound (classic)", L"mmsys.cpl"},
    {L"mouse properties|mouse pointer|pointer options|double click speed", L"Mouse properties", L"main.cpl"},
    {L"date and time|set the time and date|change the time zone|internet time", L"Date and time", L"timedate.cpl"},
    {L"internet options|internet properties|proxy|browser security", L"Internet options", L"inetcpl.cpl"},
    {L"windows firewall|firewall|allow an app through firewall", L"Windows Defender Firewall", L"firewall.cpl"},
    {L"region|regional settings|change date and time formats|number format", L"Region", L"intl.cpl"},
    {L"system properties|environment variables|env vars", L"System properties", L"sysdm.cpl"},
    {L"task manager|processes", L"Task Manager", L"taskmgr.exe"},
    {L"event viewer|logs|system logs", L"Event Viewer", L"eventvwr.msc"},
    {L"computer management", L"Computer Management", L"compmgmt.msc"},
    {L"local users and groups|users and groups", L"Local users and groups", L"lusrmgr.msc"},
    {L"task scheduler|scheduled tasks", L"Task Scheduler", L"taskschd.msc"},
    {L"group policy|gpedit", L"Group Policy Editor", L"gpedit.msc"},
    {L"registry editor|regedit|registry", L"Registry Editor", L"regedit.exe"},
    {L"resource monitor|resmon", L"Resource Monitor", L"resmon.exe"},
    {L"performance monitor|perfmon", L"Performance Monitor", L"perfmon.msc"},
    {L"system configuration|msconfig|boot options", L"System Configuration", L"msconfig.exe"},
    {L"system information|msinfo|hardware info", L"System Information", L"msinfo32.exe"},
    {L"disk cleanup|clean up disk|free up space", L"Disk Cleanup", L"cleanmgr.exe"},
    {L"windows security|antivirus|defender|virus protection", L"Windows Security", L"windowsdefender:"},
    {L"remote desktop|rdp", L"Remote Desktop", L"mstsc.exe"},
    {L"character map|special characters", L"Character Map", L"charmap.exe"},
    {L"on-screen keyboard|virtual keyboard", L"On-screen keyboard", L"osk.exe"},
    {L"magnifier|zoom screen", L"Magnifier", L"magnify.exe"},
    {L"fonts|install fonts|font settings", L"Fonts", L"ms-settings:fonts"},
    {L"optional features|windows features|turn windows features on or off", L"Windows features", L"optionalfeatures.exe"},
    {L"user accounts|add a user|family|other users", L"Other users", L"ms-settings:otherusers"},
    {L"sign-in options|password|pin|windows hello", L"Sign-in options", L"ms-settings:signinoptions"},
    {L"clipboard settings|clipboard history", L"Clipboard", L"ms-settings:clipboard"},
    {L"projecting|project to this pc|cast settings", L"Projecting to this PC", L"ms-settings:project"},
    {L"multitasking|snap windows|virtual desktops", L"Multitasking", L"ms-settings:multitasking"},
    {L"troubleshoot|troubleshooter|fix problems", L"Troubleshoot", L"ms-settings:troubleshoot"},
    {L"recovery|reset this pc|factory reset", L"Recovery", L"ms-settings:recovery"},
    {L"activation|product key|licence|license", L"Activation", L"ms-settings:activation"},
    {L"proxy settings|network proxy", L"Proxy", L"ms-settings:network-proxy"},
    {L"data usage|metered connection", L"Data usage", L"ms-settings:datausage"},
    {L"speech|voice typing|dictation", L"Speech", L"ms-settings:speech"},
    {L"hdr|color calibration|advanced display|refresh rate", L"Advanced display", L"ms-settings:display-advanced"},
    {L"graphics settings|gpu preference|graphics performance", L"Graphics", L"ms-settings:display-advancedgraphics"},
    {L"lock screen|screen saver", L"Lock screen", L"ms-settings:lockscreen"},
    {L"start menu settings|start layout|recommended", L"Start settings", L"ms-settings:personalization-start"},
    {L"autoplay|usb autoplay", L"AutoPlay", L"ms-settings:autoplay"},
    {L"usb|usb settings", L"USB", L"ms-settings:usb"},
    {L"nearby sharing|share nearby", L"Nearby sharing", L"ms-settings:crossdevice"},
    {L"find my device|device location", L"Find my device", L"ms-settings:findmydevice"},
    {L"location privacy|location services", L"Location privacy", L"ms-settings:privacy-location"},
    {L"focus sessions|focus", L"Focus sessions", L"ms-settings:focus"},
};

// "10", "10m", "1h30", "90s", "1h 30m" -> milliseconds (a bare number = minutes). 0 = not a duration.
long long ParseDuration(const std::wstring& t) {
    long long total = 0, cur = 0;
    bool have = false, any = false;
    for (size_t i = 0; i < t.size(); ++i) {
        const wchar_t c = t[i];
        if (iswdigit(c)) { cur = cur * 10 + (c - L'0'); have = true; if (cur > 100000) return 0; }
        else if (c == L'h' || c == L'm' || c == L's') {
            if (!have) return 0;
            total += cur * (c == L'h' ? 3600000LL : c == L'm' ? 60000LL : 1000LL);
            cur = 0; have = false; any = true;
        } else if (iswspace(c)) continue;
        else return 0;
    }
    if (have) total += cur * (any ? 60000LL : 60000LL);  // "1h30": the trailing 30 is minutes
    return total;
}

std::wstring Urlenc(const std::wstring& s) {
    std::string u8;
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    u8.resize((size_t)std::max(n, 0));
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), u8.data(), n, nullptr, nullptr);
    std::wstring o;
    for (unsigned char c : u8) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (wchar_t)c;
        else { wchar_t b[4]; swprintf_s(b, L"%%%02X", c); o += b; }
    }
    return o;
}

}  // namespace

// ---- web shortcuts: "g cats", "yt lofi" ---------------------------------------------------------------------------
struct WebPrefix { std::wstring key, label, url; };
std::vector<WebPrefix>& WebTable() {
    static std::vector<WebPrefix> t = {
        {L"g", L"Google", L"https://www.google.com/search?q={q}"},
        {L"yt", L"YouTube", L"https://www.youtube.com/results?search_query={q}"},
        {L"gh", L"GitHub", L"https://github.com/search?q={q}"},
        {L"w", L"Wikipedia", L"https://en.wikipedia.org/w/index.php?search={q}"},
        {L"so", L"Stack Overflow", L"https://stackoverflow.com/search?q={q}"},
        {L"maps", L"Google Maps", L"https://www.google.com/maps/search/{q}"},
        {L"tr", L"Google Translate", L"https://translate.google.com/?sl=auto&tl=en&text={q}"},
        {L"ddg", L"DuckDuckGo", L"https://duckduckgo.com/?q={q}"},
        {L"r", L"Reddit", L"https://www.reddit.com/search/?q={q}"},
        {L"a", L"Amazon", L"https://www.amazon.com/s?k={q}"},
    };
    return t;
}
std::mutex& WebMtx() { static std::mutex m; return m; }

void Launcher::SetWebPrefixes(const std::vector<std::wstring>& custom) {
    std::lock_guard<std::mutex> g(WebMtx());
    for (const std::wstring& e : custom) {
        const size_t eq = e.find(L'=');
        if (eq == std::wstring::npos || eq == 0 || e.find(L"{q}", eq) == std::wstring::npos) continue;
        WebPrefix p{Lower(e.substr(0, eq)), L"", e.substr(eq + 1)};
        size_t a = p.url.find(L"://") == std::wstring::npos ? 0 : p.url.find(L"://") + 3, b = p.url.find(L'/', a);
        p.label = p.url.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a);
        auto& t = WebTable();
        bool done = false;
        for (auto& x : t) if (x.key == p.key) { x = p; done = true; }
        if (!done) t.push_back(p);
    }
}

void Launcher::Search(const std::wstring& qin, const std::vector<std::wstring>& recent, std::vector<LItem>& out) const {
    out.clear();
    const std::wstring qs = Trim(qin);
    if (qs.empty()) return;
    const std::wstring q = Lower(qs);

    {   // "g cats" -> a web search straight away, always the first row
        std::wstring lead = qin;
        size_t a = 0;
        while (a < lead.size() && iswspace(lead[a])) ++a;
        const size_t sp = lead.find(L' ', a);
        if (sp != std::wstring::npos) {
            const std::wstring key = Lower(lead.substr(a, sp - a)), rest = Trim(lead.substr(sp));
            std::lock_guard<std::mutex> g(WebMtx());
            for (const WebPrefix& p : WebTable()) {
                if (p.key != key) continue;
                LItem it;
                it.kind = LKind::Web;
                it.title = rest.empty() ? L"Search " + p.label + L"..." : L"Search " + p.label + L" for \u201C" + rest + L"\u201D";
                it.sub = rest.empty() ? L"Type what to look for" : L"Enter to open in your browser";
                std::wstring url = p.url, enc = Urlenc(rest);
                const size_t at = url.find(L"{q}");
                if (at != std::wstring::npos) url.replace(at, 3, enc);
                it.target = url;
                it.score = 6000;
                out.push_back(std::move(it));
                break;
            }
        }
    }

    std::wstring res, pretty;
    {  // currency: parsed now, the rate is fetched only when Enter is pressed
        std::wstring ct, ctarget;
        if (ParseCurrency(qs, ct, ctarget)) {
            LItem it;
            it.kind = LKind::Command;
            it.cmd = kCmdCurrency;
            it.title = ct;
            it.sub = L"Enter to get today's rate and copy it";
            it.target = ctarget;
            it.tag = L"Currency";
            it.score = 5250;
            out.push_back(std::move(it));
        }
    }
    {  // unit conversions, the time somewhere else, "15% of 200"
        std::wstring at, as, ac;
        if (AnswerQuery(qs, at, as, ac)) {
            LItem it;
            it.kind = LKind::Calc;
            it.title = at;
            it.sub = as;
            it.target = ac;
            it.score = 5200;
            out.push_back(std::move(it));
        }
    }
    if (LauncherCalc(qs, res, pretty)) {
        LItem it;
        it.kind = LKind::Calc;
        it.title = res;
        it.sub = pretty + L"   Enter to copy";
        it.target = res;
        it.score = 5000;
        out.push_back(std::move(it));
    } else {  // "8*" or "(3+4)*": show what you have so far while you keep typing
        std::wstring t = qs;
        while (!t.empty() && (iswspace(t.back()) || wcschr(L"+-*/^(\u00D7\u00F7", t.back()))) t.pop_back();
        if (!t.empty() && t != qs && LauncherCalc(t, res, pretty, true)) {
            LItem it;
            it.kind = LKind::Calc;
            it.title = res;
            it.sub = qs + L"   keep typing ...";
            it.target = res;
            it.score = 5000;
            out.push_back(std::move(it));
        }
    }

    // typed commands with a value: "timer 10", "volume 30"
    {
        const size_t sp = q.find(L' ');
        const std::wstring head = sp == std::wstring::npos ? q : q.substr(0, sp);
        const std::wstring tail = sp == std::wstring::npos ? L"" : Trim(q.substr(sp + 1));
        if (head == L"timer" || head == L"t" || head == L"countdown") {
            const long long ms = ParseDuration(tail);
            LItem it;
            it.kind = LKind::Command;
            it.cmd = kCmdTimer;
            it.title = L"Timer";
            if (ms > 0) {
                it.num = (double)ms;
                const long long m = ms / 60000, s2 = (ms / 1000) % 60;
                wchar_t b[48];
                if (m >= 60) swprintf_s(b, L"%lldh %02lldm", m / 60, m % 60);
                else if (s2) swprintf_s(b, L"%lldm %02llds", m, s2);
                else swprintf_s(b, L"%lld min", m);
                it.sub = std::wstring(L"Start a ") + b + L" timer";
                it.score = 4800;
                out.push_back(std::move(it));
            } else if (head == L"timer") {
                it.sub = L"Type a time: timer 10, timer 1h30, timer 90s";
                it.score = 600;
                out.push_back(std::move(it));
            }
        } else if (head == L"volume" || head == L"vol") {
            const int v = _wtoi(tail.c_str());
            if (!tail.empty() && v >= 0 && v <= 100) {
                LItem it;
                it.kind = LKind::Command;
                it.cmd = kCmdVolume;
                it.num = v / 100.0;
                wchar_t b[48];
                swprintf_s(b, L"Volume %d%%", v);
                it.title = b;
                it.sub = L"Music volume";
                it.score = 4800;
                out.push_back(std::move(it));
            }
        }
    }

    if (q.size() >= 2) {
        for (const Kw& k : kCommands) {
            int best = 0;
            const wchar_t* s = k.words;
            // keywords are single words or the phrases "shut down", "power off", "sign out", "log off"
            std::wstring all = k.words;
            for (const wchar_t* ph : {L"shut down", L"power off", L"sign out", L"log off", L"play pause"}) {
                const size_t f = all.find(ph);
                if (f != std::wstring::npos) {
                    best = std::max(best, NameScore(ph, q));
                    all.erase(f, wcslen(ph));
                }
            }
            (void)s;
            size_t pos = 0;
            while (pos < all.size()) {
                size_t e = all.find(L' ', pos);
                if (e == std::wstring::npos) e = all.size();
                if (e > pos) best = std::max(best, NameScore(all.substr(pos, e - pos), q));
                pos = e + 1;
            }
            if (best >= 700) {
                LItem it;
                it.kind = k.cmd >= kCmdLock ? LKind::Power : LKind::Command;
                it.cmd = k.cmd;
                it.title = k.title;
                it.sub = k.sub;
                it.confirm = k.confirm;
                it.score = 1500 + best / 2;
                out.push_back(std::move(it));
            }
        }
    }

    if (q.size() >= 2) {  // Windows settings pages and tools
        for (const SettingKw& k : kSettings) {
            std::wstring lt = k.title;
            for (auto& c : lt) c = (wchar_t)towlower(c);
            int best = NameScore(lt, q);
            std::wstring all = k.words;
            size_t pos = 0;
            while (pos <= all.size()) {
                size_t e = all.find(L'|', pos);
                if (e == std::wstring::npos) e = all.size();
                if (e > pos) best = std::max(best, NameScore(all.substr(pos, e - pos), q));
                pos = e + 1;
            }
            if (best >= 700) {
                LItem it;
                it.kind = LKind::Command;
                it.cmd = kCmdSetting;
                it.target = k.target;
                it.title = k.title;
                it.sub = L"Windows settings";
                it.score = 1300 + best / 2;
                out.push_back(std::move(it));
            }
        }
    }

    std::shared_ptr<const Index> idx;
    {
        std::lock_guard<std::mutex> g(mtx_);
        idx = idx_;
    }
    if (idx) {
        for (const Entry& e : idx->apps) {
            int sc = NameScore(e.lname, q);
            if (!sc) continue;
            for (size_t r = 0; r < recent.size() && r < 30; ++r)  // apps you launch rise: the newer, the higher
                if (recent[r] == e.target) { sc += std::max(260 - (int)r * 18, 40); break; }
            LItem it;
            it.kind = LKind::App;
            it.title = e.name;
            it.sub.clear();
            it.target = e.target;
            it.score = 2000 + sc;
            out.push_back(std::move(it));
        }
        {  // near misses and loose letter matches only show when nothing matches properly
            bool solid = false;
            for (const LItem& a : out) if (a.kind == LKind::App && a.score - 2000 >= 400) { solid = true; break; }
            if (solid)
                out.erase(std::remove_if(out.begin(), out.end(), [](const LItem& a) { return a.kind == LKind::App && a.score - 2000 < 400; }), out.end());
        }
        int files = 0;
        for (const Entry& e : idx->files) {
            const int sc = NameScore(e.lname, q);
            if (!sc || sc < 400) continue;
            LItem it;
            it.kind = LKind::File;
            it.title = e.name;
            it.sub = L"Recent";
            it.target = e.target;
            it.score = 1000 + sc - files * 5;
            out.push_back(std::move(it));
            if (++files >= 4) break;
        }
    }

    std::sort(out.begin(), out.end(), [](const LItem& a, const LItem& b) { return a.score > b.score; });
    if (out.size() > 40) out.resize(40);  // plenty in reserve: only 7 rows show, the list scrolls

    LItem fs;  // always there at the bottom: the two hand-offs
    fs.kind = LKind::FileSearch;
    fs.title = L"Search files for “" + qs + L"”";
    fs.sub = L"Windows Search";
    fs.target = L"search-ms:displayname=Search&query=" + Urlenc(qs);
    fs.score = 5;
    out.push_back(std::move(fs));
    LItem web;
    web.kind = LKind::Web;
    web.title = L"Search the web for “" + qs + L"”";
    web.sub = L"Opens your browser";
    web.target = L"https://www.google.com/search?q=" + Urlenc(qs);
    web.score = 4;
    out.push_back(std::move(web));
}

int LauncherNameScore(const std::wstring& name, const std::wstring& q) { return NameScore(name, q); }

}  // namespace mydock
