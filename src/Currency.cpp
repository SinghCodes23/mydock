#include "Currency.h"

#include <winhttp.h>

#include <ctime>
#include <map>
#include <mutex>
#include <thread>

namespace mydock {

namespace {

const wchar_t* const kCodes[] = {L"AED", L"USD", L"EUR", L"GBP", L"INR", L"JPY", L"CNY", L"AUD", L"CAD", L"CHF", L"SEK", L"NOK", L"DKK",
                                 L"NZD", L"SGD", L"HKD", L"KRW", L"MXN", L"BRL", L"ZAR", L"TRY", L"PLN", L"CZK", L"HUF", L"ILS",
                                 L"THB", L"IDR", L"MYR", L"PHP", L"RON", L"BGN", L"ISK"};

bool IsCode(const std::wstring& s) {
    for (const wchar_t* c : kCodes) if (s == c) return true;
    return false;
}

std::wstring Up(std::wstring s) { for (auto& c : s) c = (wchar_t)towupper(c); return s; }

// "usd", "us", "dollars", "rupee", "rs" ... -> "USD" / "INR". "" if it is not a currency we know.
std::wstring Canon(const std::wstring& lower) {
    static const struct { const wchar_t* word; const wchar_t* code; } kAlias[] = {
        {L"us", L"USD"},      {L"usa", L"USD"},    {L"dollar", L"USD"},   {L"dollars", L"USD"},  {L"bucks", L"USD"},   {L"$", L"USD"},
        {L"euro", L"EUR"},    {L"euros", L"EUR"},  {L"pound", L"GBP"},    {L"pounds", L"GBP"},   {L"sterling", L"GBP"}, {L"quid", L"GBP"},
        {L"rupee", L"INR"},   {L"rupees", L"INR"}, {L"rs", L"INR"},       {L"inr", L"INR"},      {L"yen", L"JPY"},      {L"yuan", L"CNY"},
        {L"rmb", L"CNY"},     {L"franc", L"CHF"},  {L"francs", L"CHF"},   {L"won", L"KRW"},      {L"peso", L"MXN"},     {L"real", L"BRL"},
        {L"rand", L"ZAR"},    {L"lira", L"TRY"},   {L"baht", L"THB"},     {L"dirham", L"AED"},   {L"dirhams", L"AED"}};
    for (const auto& a : kAlias) if (lower == a.word) return a.code;
    const std::wstring u = Up(lower);
    return IsCode(u) ? u : L"";
}

std::mutex g_mtx;
std::map<std::wstring, std::pair<double, time_t>> g_rates;  // "USD>INR" -> (rate for 1, when fetched)

std::string Get(const std::wstring& path) {
    std::string body;
    HINTERNET ses = WinHttpOpen(L"mydock/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return body;
    WinHttpSetTimeouts(ses, 4000, 4000, 5000, 6000);
    HINTERNET con = WinHttpConnect(ses, L"api.frankfurter.dev", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD n = 0;
        char buf[2048];
        while (WinHttpReadData(req, buf, sizeof buf, &n) && n) body.append(buf, n);
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return body;
}

std::wstring Money(double v) {
    wchar_t b[64];
    swprintf(b, 64, v >= 100 ? L"%.2f" : v >= 1 ? L"%.3f" : L"%.5f", v);
    std::wstring s = b;
    size_t dot = s.find(L'.');
    if (dot == std::wstring::npos) dot = s.size();
    for (int i = (int)dot - 3; i > 0; i -= 3) s.insert((size_t)i, L",");
    return s;
}

}  // namespace

bool ParseCurrency(const std::wstring& q, std::wstring& title, std::wstring& target) {
    size_t i = 0;
    while (i < q.size() && q[i] == L' ') ++i;
    if (i < q.size() && q[i] == L'$') {  // "$100 to inr" -> "100 usd to inr"
        std::wstring rest = q.substr(i + 1);
        size_t d = 0;
        while (d < rest.size() && (iswdigit(rest[d]) || rest[d] == L'.' || rest[d] == L',')) ++d;
        return d > 0 && ParseCurrency(rest.substr(0, d) + L" usd" + rest.substr(d), title, target);
    }
    size_t j = i;
    while (j < q.size() && (iswdigit(q[j]) || q[j] == L'.' || q[j] == L',')) ++j;
    if (j == i) return false;
    std::wstring num;
    for (size_t k = i; k < j; ++k) if (q[k] != L',') num += q[k];
    wchar_t* end = nullptr;
    const double amount = wcstod(num.c_str(), &end);
    if (!end || *end || amount <= 0) return false;
    // the rest: FROM [in|to|->|=] TO
    std::wstring rest = q.substr(j), t;
    for (auto& c : rest) c = (wchar_t)towlower(c);
    std::wstring tok[4];
    int n = 0;
    for (size_t k = 0; k < rest.size();) {
        while (k < rest.size() && (rest[k] == L' ' || rest[k] == L'=')) ++k;
        if (k >= rest.size()) break;
        size_t s = k;
        if (rest.compare(k, 2, L"->") == 0) { k += 2; tok[n++ % 4] = L"->"; if (n > 3) return false; continue; }
        while (k < rest.size() && rest[k] != L' ' && rest[k] != L'=' && rest.compare(k, 2, L"->") != 0) ++k;
        if (n > 3) return false;
        tok[n++] = rest.substr(s, k - s);
    }
    if (n == 3 && (tok[1] == L"in" || tok[1] == L"to" || tok[1] == L"->")) {}
    else if (n == 2) {}
    else return false;
    const std::wstring from = Canon(tok[0]), to = Canon(tok[n - 1]);
    if (from.empty() || to.empty() || from == to) return false;
    wchar_t nb[48];
    swprintf(nb, 48, L"%.6g", amount);
    target = std::wstring(nb) + L"|" + from + L"|" + to;
    title = Money(amount) + L" " + from + L" to " + to;
    return true;
}

void CurrencyAsync(HWND hwnd, UINT msg, const std::wstring& target) {
    std::thread([=] {
        const size_t a = target.find(L'|'), b = target.find(L'|', a + 1);
        const double amount = wcstod(target.c_str(), nullptr);
        const std::wstring from = target.substr(a + 1, b - a - 1), to = target.substr(b + 1);
        const std::wstring key = from + L">" + to;
        double rate = 0;
        std::wstring err;
        {
            std::lock_guard<std::mutex> g(g_mtx);
            const auto it = g_rates.find(key);
            if (it != g_rates.end() && time(nullptr) - it->second.second < 6 * 3600) rate = it->second.first;
        }
        if (rate <= 0) {
            const std::string body = Get(L"/v1/latest?base=" + from + L"&symbols=" + to);
            std::string code;
            for (const wchar_t c : to) code += (char)c;  // currency codes are plain A-Z
            const std::string needle = "\"" + code + "\":";
            const size_t p = body.find(needle);
            if (p != std::string::npos) rate = atof(body.c_str() + p + needle.size());
            if (rate > 0) {
                std::lock_guard<std::mutex> g(g_mtx);
                g_rates[key] = {rate, time(nullptr)};
            } else err = L"No connection (rates are fetched only when you press Enter)";
        }
        std::wstring out = err;
        if (err.empty()) out = Money(amount) + L" " + from + L" = " + Money(amount * rate) + L" " + to;
        PostMessageW(hwnd, msg, err.empty() ? 1 : 0, (LPARAM) new std::wstring(out));
    }).detach();
}

}  // namespace mydock
