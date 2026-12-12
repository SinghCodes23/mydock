#include "Answers.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace mydock {
namespace {

std::wstring Low(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}
std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// ---- units
enum class Cat { Length, Mass, Volume, Speed, Data, Time, Area, Temp };
struct Unit { Cat cat; double f; const wchar_t* sym; };  // f = how many base units (m, kg, l, m/s, byte, s, m2) one of these is

const std::unordered_map<std::wstring, Unit>& Units() {
    static const std::unordered_map<std::wstring, Unit> m = [] {
        std::unordered_map<std::wstring, Unit> u;
        auto add = [&](std::initializer_list<const wchar_t*> names, Cat c, double f, const wchar_t* sym) {
            for (auto* n : names) u[n] = {c, f, sym};
        };
        add({L"m", L"meter", L"meters", L"metre", L"metres"}, Cat::Length, 1.0, L"m");
        add({L"km", L"kilometer", L"kilometers", L"kilometre", L"kilometres", L"kms"}, Cat::Length, 1000.0, L"km");
        add({L"cm", L"centimeter", L"centimeters", L"centimetre", L"centimetres"}, Cat::Length, 0.01, L"cm");
        add({L"mm", L"millimeter", L"millimeters", L"millimetre", L"millimetres"}, Cat::Length, 0.001, L"mm");
        add({L"mi", L"mile", L"miles"}, Cat::Length, 1609.344, L"mi");
        add({L"yd", L"yard", L"yards"}, Cat::Length, 0.9144, L"yd");
        add({L"ft", L"foot", L"feet"}, Cat::Length, 0.3048, L"ft");
        add({L"in", L"inch", L"inches"}, Cat::Length, 0.0254, L"in");
        add({L"nmi", L"nautical mile", L"nautical miles"}, Cat::Length, 1852.0, L"nmi");
        add({L"kg", L"kilogram", L"kilograms", L"kilo", L"kilos", L"kgs"}, Cat::Mass, 1.0, L"kg");
        add({L"g", L"gram", L"grams"}, Cat::Mass, 0.001, L"g");
        add({L"mg", L"milligram", L"milligrams"}, Cat::Mass, 1e-6, L"mg");
        add({L"lb", L"lbs", L"pound", L"pounds"}, Cat::Mass, 0.45359237, L"lb");
        add({L"oz", L"ounce", L"ounces"}, Cat::Mass, 0.028349523125, L"oz");
        add({L"st", L"stone", L"stones"}, Cat::Mass, 6.35029318, L"st");
        add({L"t", L"tonne", L"tonnes", L"metric ton", L"metric tons"}, Cat::Mass, 1000.0, L"t");
        add({L"l", L"liter", L"liters", L"litre", L"litres"}, Cat::Volume, 1.0, L"L");
        add({L"ml", L"milliliter", L"milliliters", L"millilitre", L"millilitres"}, Cat::Volume, 0.001, L"mL");
        add({L"gal", L"gallon", L"gallons"}, Cat::Volume, 3.785411784, L"gal");
        add({L"qt", L"quart", L"quarts"}, Cat::Volume, 0.946352946, L"qt");
        add({L"pt", L"pint", L"pints"}, Cat::Volume, 0.473176473, L"pt");
        add({L"cup", L"cups"}, Cat::Volume, 0.2365882365, L"cup");
        add({L"floz", L"fl oz", L"fluid ounce", L"fluid ounces"}, Cat::Volume, 0.0295735295625, L"fl oz");
        add({L"tbsp", L"tablespoon", L"tablespoons"}, Cat::Volume, 0.01478676478125, L"tbsp");
        add({L"tsp", L"teaspoon", L"teaspoons"}, Cat::Volume, 0.00492892159375, L"tsp");
        add({L"m/s", L"mps"}, Cat::Speed, 1.0, L"m/s");
        add({L"km/h", L"kmh", L"kph", L"kmph"}, Cat::Speed, 1.0 / 3.6, L"km/h");
        add({L"mph", L"mi/h"}, Cat::Speed, 0.44704, L"mph");
        add({L"kn", L"knot", L"knots", L"kt"}, Cat::Speed, 0.514444444, L"kn");
        add({L"b", L"byte", L"bytes"}, Cat::Data, 1.0, L"B");
        add({L"kb", L"kilobyte", L"kilobytes"}, Cat::Data, 1e3, L"KB");
        add({L"mb", L"megabyte", L"megabytes"}, Cat::Data, 1e6, L"MB");
        add({L"gb", L"gigabyte", L"gigabytes"}, Cat::Data, 1e9, L"GB");
        add({L"tb", L"terabyte", L"terabytes"}, Cat::Data, 1e12, L"TB");
        add({L"kib"}, Cat::Data, 1024.0, L"KiB");
        add({L"mib"}, Cat::Data, 1048576.0, L"MiB");
        add({L"gib"}, Cat::Data, 1073741824.0, L"GiB");
        add({L"tib"}, Cat::Data, 1099511627776.0, L"TiB");
        add({L"bit", L"bits"}, Cat::Data, 0.125, L"bit");
        add({L"ms", L"millisecond", L"milliseconds"}, Cat::Time, 0.001, L"ms");
        add({L"s", L"sec", L"secs", L"second", L"seconds"}, Cat::Time, 1.0, L"s");
        add({L"min", L"mins", L"minute", L"minutes"}, Cat::Time, 60.0, L"min");
        add({L"h", L"hr", L"hrs", L"hour", L"hours"}, Cat::Time, 3600.0, L"h");
        add({L"d", L"day", L"days"}, Cat::Time, 86400.0, L"d");
        add({L"wk", L"week", L"weeks"}, Cat::Time, 604800.0, L"wk");
        add({L"yr", L"year", L"years"}, Cat::Time, 31557600.0, L"yr");
        add({L"m2", L"sqm", L"square meter", L"square meters", L"sq m"}, Cat::Area, 1.0, L"m²");
        add({L"km2", L"sqkm", L"square kilometer", L"square kilometers", L"sq km"}, Cat::Area, 1e6, L"km²");
        add({L"ha", L"hectare", L"hectares"}, Cat::Area, 1e4, L"ha");
        add({L"acre", L"acres"}, Cat::Area, 4046.8564224, L"acre");
        add({L"ft2", L"sqft", L"square foot", L"square feet", L"sq ft"}, Cat::Area, 0.09290304, L"ft²");
        add({L"mi2", L"sqmi", L"square mile", L"square miles", L"sq mi"}, Cat::Area, 2589988.110336, L"mi²");
        add({L"c", L"°c", L"celsius", L"centigrade"}, Cat::Temp, 1.0, L"°C");
        add({L"f", L"°f", L"fahrenheit"}, Cat::Temp, 2.0, L"°F");
        add({L"k", L"kelvin"}, Cat::Temp, 3.0, L"K");
        return u;
    }();
    return m;
}

bool FindUnit(std::wstring s, Unit& u) {
    s = Low(Trim(s));
    while (!s.empty() && (s.back() == L'.' || s.back() == L'?')) s.pop_back();
    const auto& m = Units();
    auto it = m.find(s);
    if (it == m.end()) return false;
    u = it->second;
    return true;
}

std::wstring Num(double v) {
    wchar_t b[64];
    if (v == 0.0) return L"0";
    const double a = std::fabs(v);
    if (a >= 1e15 || a < 1e-7) swprintf_s(b, L"%.6g", v);
    else {
        const int dec = a >= 1000.0 ? 2 : a >= 1.0 ? 4 : a >= 0.01 ? 6 : 9;
        swprintf_s(b, L"%.*f", dec, v);
        std::wstring s = b;
        if (s.find(L'.') != std::wstring::npos) {
            while (!s.empty() && s.back() == L'0') s.pop_back();
            if (!s.empty() && s.back() == L'.') s.pop_back();
        }
        // thousands separators on the whole part
        const size_t dot = s.find(L'.');
        std::wstring whole = dot == std::wstring::npos ? s : s.substr(0, dot), frac = dot == std::wstring::npos ? L"" : s.substr(dot);
        std::wstring sign;
        if (!whole.empty() && whole[0] == L'-') { sign = L"-"; whole.erase(0, 1); }
        std::wstring g;
        for (size_t i = 0; i < whole.size(); ++i) {
            if (i && (whole.size() - i) % 3 == 0) g += L',';
            g += whole[i];
        }
        return sign + g + frac;
    }
    return b;
}

bool Convert(double v, const Unit& a, const Unit& b, double& out) {
    if (a.cat != b.cat) return false;
    if (a.cat == Cat::Temp) {  // 1 = C, 2 = F, 3 = K
        double c = a.f == 1.0 ? v : a.f == 2.0 ? (v - 32.0) * 5.0 / 9.0 : v - 273.15;
        out = b.f == 1.0 ? c : b.f == 2.0 ? c * 9.0 / 5.0 + 32.0 : c + 273.15;
        return true;
    }
    out = v * a.f / b.f;
    return true;
}

bool ParseNumberPrefix(const std::wstring& s, double& v, std::wstring& rest) {
    size_t i = 0;
    while (i < s.size() && iswspace(s[i])) ++i;
    std::wstring n;
    size_t st = i;
    if (i < s.size() && (s[i] == L'-' || s[i] == L'+')) n += s[i++];
    bool digit = false;
    while (i < s.size() && (iswdigit(s[i]) || s[i] == L'.' || s[i] == L',')) {
        if (iswdigit(s[i])) digit = true;
        if (s[i] != L',') n += s[i];
        ++i;
    }
    (void)st;
    if (!digit) return false;
    wchar_t* end = nullptr;
    v = wcstod(n.c_str(), &end);
    rest = s.substr(i);
    return true;
}

bool TryUnits(const std::wstring& q, std::wstring& title, std::wstring& sub, std::wstring& copy) {
    std::wstring l = Low(Trim(q));
    // split at " to ", " in ", " as ", " into " or "="
    size_t cut = std::wstring::npos, cutLen = 0;
    for (const wchar_t* sep : {L" to ", L" into ", L" in ", L" as ", L"="}) {
        const size_t p = l.find(sep);
        if (p != std::wstring::npos && p < cut) { cut = p; cutLen = wcslen(sep); }
    }
    if (cut == std::wstring::npos) return false;
    double v = 0;
    std::wstring from;
    if (!ParseNumberPrefix(l.substr(0, cut), v, from)) return false;
    Unit ua, ub;
    if (!FindUnit(from, ua)) return false;
    std::wstring to = Trim(l.substr(cut + cutLen));
    double dummy;
    std::wstring r2;
    if (!to.empty() && (iswdigit(to[0]))) { if (!ParseNumberPrefix(to, dummy, r2)) return false; to = r2; }  // "5 km to 1 mi": ignore the 1
    if (!FindUnit(to, ub)) return false;
    double out = 0;
    if (!Convert(v, ua, ub, out)) return false;
    title = Num(out) + L" " + ub.sym;
    sub = Num(v) + L" " + ua.sym + L"   Enter to copy";
    copy = Num(out);
    copy.erase(std::remove(copy.begin(), copy.end(), L','), copy.end());
    return true;
}

// ---- time in another place
struct City { const wchar_t* names; const wchar_t* zone; const wchar_t* label; };
const City kCities[] = {
    {L"utc|gmt|zulu", L"UTC", L"UTC"},
    {L"tokyo|japan|jst|osaka", L"Tokyo Standard Time", L"Tokyo"},
    {L"seoul|korea", L"Korea Standard Time", L"Seoul"},
    {L"beijing|shanghai|china|hong kong|hongkong|shenzhen", L"China Standard Time", L"China"},
    {L"taipei|taiwan", L"Taipei Standard Time", L"Taipei"},
    {L"singapore|manila|kuala lumpur|malaysia|philippines", L"Singapore Standard Time", L"Singapore"},
    {L"bangkok|jakarta|hanoi|vietnam|thailand|indonesia", L"SE Asia Standard Time", L"Bangkok"},
    {L"delhi|new delhi|mumbai|india|kolkata|bangalore|bengaluru|chennai|hyderabad|ist", L"India Standard Time", L"India"},
    {L"kathmandu|nepal", L"Nepal Standard Time", L"Kathmandu"},
    {L"colombo|sri lanka", L"Sri Lanka Standard Time", L"Colombo"},
    {L"dhaka|bangladesh", L"Bangladesh Standard Time", L"Dhaka"},
    {L"karachi|lahore|islamabad|pakistan", L"Pakistan Standard Time", L"Pakistan"},
    {L"dubai|abu dhabi|uae", L"Arabian Standard Time", L"Dubai"},
    {L"riyadh|saudi|doha|qatar|kuwait", L"Arab Standard Time", L"Riyadh"},
    {L"tehran|iran", L"Iran Standard Time", L"Tehran"},
    {L"moscow|russia", L"Russian Standard Time", L"Moscow"},
    {L"istanbul|turkey|ankara", L"Turkey Standard Time", L"Istanbul"},
    {L"cairo|egypt", L"Egypt Standard Time", L"Cairo"},
    {L"nairobi|kenya|addis ababa", L"E. Africa Standard Time", L"Nairobi"},
    {L"lagos|nigeria|kinshasa", L"W. Central Africa Standard Time", L"Lagos"},
    {L"johannesburg|cape town|south africa", L"South Africa Standard Time", L"Johannesburg"},
    {L"athens|greece|bucharest|romania", L"GTB Standard Time", L"Athens"},
    {L"kyiv|kiev|ukraine|helsinki|finland|riga|vilnius|tallinn|sofia", L"FLE Standard Time", L"Kyiv"},
    {L"paris|france|madrid|spain|brussels|copenhagen|denmark", L"Romance Standard Time", L"Paris"},
    {L"berlin|germany|amsterdam|netherlands|rome|italy|vienna|austria|stockholm|sweden|oslo|norway|zurich|switzerland|cet", L"W. Europe Standard Time", L"Berlin"},
    {L"warsaw|poland|prague|budapest", L"Central Europe Standard Time", L"Warsaw"},
    {L"london|uk|britain|england|dublin|ireland|lisbon|portugal", L"GMT Standard Time", L"London"},
    {L"reykjavik|iceland", L"Greenwich Standard Time", L"Reykjavik"},
    {L"new york|nyc|boston|miami|washington|atlanta|toronto|montreal|est|edt|eastern", L"Eastern Standard Time", L"New York"},
    {L"chicago|dallas|houston|austin|cst|cdt|central time", L"Central Standard Time", L"Chicago"},
    {L"denver|salt lake|phoenix|mst|mdt|mountain", L"Mountain Standard Time", L"Denver"},
    {L"los angeles|la|san francisco|sf|seattle|portland|las vegas|vancouver|pst|pdt|pacific", L"Pacific Standard Time", L"Los Angeles"},
    {L"anchorage|alaska", L"Alaskan Standard Time", L"Anchorage"},
    {L"honolulu|hawaii", L"Hawaiian Standard Time", L"Honolulu"},
    {L"mexico city|mexico", L"Central Standard Time (Mexico)", L"Mexico City"},
    {L"bogota|lima|colombia|peru", L"SA Pacific Standard Time", L"Bogota"},
    {L"sao paulo|brazil|rio|buenos aires|argentina", L"E. South America Standard Time", L"Sao Paulo"},
    {L"santiago|chile", L"Pacific SA Standard Time", L"Santiago"},
    {L"sydney|melbourne|canberra|australia", L"AUS Eastern Standard Time", L"Sydney"},
    {L"perth", L"W. Australia Standard Time", L"Perth"},
    {L"brisbane", L"E. Australia Standard Time", L"Brisbane"},
    {L"auckland|new zealand|wellington", L"New Zealand Standard Time", L"Auckland"},
};

bool ZoneNow(const wchar_t* key, SYSTEMTIME& local) {
    SYSTEMTIME utc;
    GetSystemTime(&utc);
    if (wcscmp(key, L"UTC") == 0) { local = utc; return true; }
    DYNAMIC_TIME_ZONE_INFORMATION dz{};
    for (DWORD i = 0; EnumDynamicTimeZoneInformation(i, &dz) == ERROR_SUCCESS; ++i)
        if (wcscmp(dz.TimeZoneKeyName, key) == 0) return SystemTimeToTzSpecificLocalTimeEx(&dz, &utc, &local) != 0;
    return false;
}

long long Minutes(const SYSTEMTIME& t) {
    FILETIME ft;
    SystemTimeToFileTime(&t, &ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (long long)(u.QuadPart / 600000000ull);
}

bool TryTime(const std::wstring& q, std::wstring& title, std::wstring& sub, std::wstring& copy) {
    std::wstring l = Low(Trim(q));
    std::wstring place;
    auto strip = [&](const wchar_t* pre) {
        const size_t n = wcslen(pre);
        if (l.compare(0, n, pre) == 0) { place = Trim(l.substr(n)); return true; }
        return false;
    };
    if (!(strip(L"time in ") || strip(L"time at ") || strip(L"time ") || strip(L"what time is it in ") || strip(L"current time in "))) {
        const wchar_t* suf = L" time";
        const size_t n = wcslen(suf);
        if (l.size() > n && l.compare(l.size() - n, n, suf) == 0) place = Trim(l.substr(0, l.size() - n));
        else return false;
    }
    while (!place.empty() && place.back() == L'?') place.pop_back();
    if (place.size() < 2) return false;
    const City* found = nullptr;
    for (const City& c : kCities) {
        std::wstring names = c.names;
        size_t pos = 0;
        while (pos <= names.size()) {
            size_t e = names.find(L'|', pos);
            if (e == std::wstring::npos) e = names.size();
            if (names.substr(pos, e - pos) == place) { found = &c; break; }
            pos = e + 1;
        }
        if (found) break;
    }
    if (!found) return false;
    SYSTEMTIME there, here;
    if (!ZoneNow(found->zone, there)) return false;
    GetLocalTime(&here);
    wchar_t tm[40] = L"", dt[48] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &there, nullptr, tm, 40);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &there, L"ddd d MMM", dt, 48, nullptr);
    const long long diff = Minutes(there) - Minutes(here);
    std::wstring rel;
    if (diff == 0) rel = L"same time as you";
    else {
        const long long a = diff < 0 ? -diff : diff;
        rel = std::to_wstring(a / 60) + L"h" + (a % 60 ? L" " + std::to_wstring(a % 60) + L"m" : L"") + (diff > 0 ? L" ahead of you" : L" behind you");
    }
    title = tm;
    sub = std::wstring(found->label) + L"  ·  " + dt + L"  ·  " + rel;
    copy = tm;
    return true;
}

// "15% of 200"
bool TryPercent(const std::wstring& q, std::wstring& title, std::wstring& sub, std::wstring& copy) {
    const std::wstring l = Low(Trim(q));
    const size_t pc = l.find(L'%');
    if (pc == std::wstring::npos) return false;
    double p = 0, n = 0;
    std::wstring rest;
    if (!ParseNumberPrefix(l.substr(0, pc), p, rest) || !Trim(rest).empty()) return false;
    std::wstring tail = Trim(l.substr(pc + 1));
    if (tail.compare(0, 3, L"of ") != 0) return false;
    std::wstring r2;
    if (!ParseNumberPrefix(tail.substr(3), n, r2) || !Trim(r2).empty()) return false;
    const double v = n * p / 100.0;
    title = Num(v);
    sub = Num(p) + L"% of " + Num(n) + L"   Enter to copy";
    copy = title;
    copy.erase(std::remove(copy.begin(), copy.end(), L','), copy.end());
    return true;
}

}  // namespace

bool AnswerQuery(const std::wstring& q, std::wstring& title, std::wstring& sub, std::wstring& copy) {
    if (q.size() < 3 || q.size() > 80) return false;
    return TryUnits(q, title, sub, copy) || TryTime(q, title, sub, copy) || TryPercent(q, title, sub, copy);
}

}  // namespace mydock
