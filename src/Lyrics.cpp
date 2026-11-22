#include "Lyrics.h"

#include <winhttp.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <thread>

namespace {
std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::string UrlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

// "Song (Official Video) [HD]" -> "Song"; the bracketed tails make lrclib searches miss.
std::wstring CleanTitle(std::wstring t) {
    for (;;) {
        const size_t a = t.find_last_of(L"([");
        if (a == std::wstring::npos || a == 0) break;
        t.erase(a);
        while (!t.empty() && (t.back() == L' ' || t.back() == L'-' || t.back() == L'|')) t.pop_back();
    }
    const size_t bar = t.find(L" | ");
    if (bar != std::wstring::npos && bar > 0) t.erase(bar);
    return t;
}

bool HttpGet(const std::wstring& path, std::string& body) {
    body.clear();
    bool ok = false;
    HINTERNET ses = WinHttpOpen(L"mydock/0.1 (+https://github.com/SinghCodes23/mydock)", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 4000, 4000, 5000, 6000);
    HINTERNET con = WinHttpConnect(ses, L"lrclib.net", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_SECURE) : nullptr;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                            WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            ok = true;
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                const size_t at = body.size();
                body.resize(at + avail);
                DWORD got = 0;
                if (!WinHttpReadData(req, body.data() + at, avail, &got)) { ok = false; break; }
                body.resize(at + got);
                if (body.size() > 2 * 1024 * 1024) break;  // lyrics are tiny; never read a runaway response
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

// ---- tiny JSON helpers: just enough for lrclib's flat objects
void AppendUtf8(std::string& o, unsigned cp) {
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}

// Value of a string field ("key":"...") inside obj, unescaped to UTF-8. false if missing or null.
bool JsonString(const std::string& obj, const char* key, std::string& out) {
    const std::string pat = std::string("\"") + key + "\":";
    size_t p = obj.find(pat);
    if (p == std::string::npos) return false;
    p += pat.size();
    while (p < obj.size() && obj[p] == ' ') ++p;
    if (p >= obj.size() || obj[p] != '"') return false;
    ++p;
    out.clear();
    while (p < obj.size() && obj[p] != '"') {
        char c = obj[p++];
        if (c != '\\' || p >= obj.size()) { out += c; continue; }
        const char e = obj[p++];
        switch (e) {
            case 'n': out += '\n'; break;
            case 'r': break;
            case 't': out += ' '; break;
            case 'u': {
                if (p + 4 > obj.size()) return false;
                unsigned cp = (unsigned)strtoul(obj.substr(p, 4).c_str(), nullptr, 16);
                p += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && p + 6 <= obj.size() && obj[p] == '\\' && obj[p + 1] == 'u') {
                    const unsigned lo = (unsigned)strtoul(obj.substr(p + 2, 4).c_str(), nullptr, 16);
                    p += 6;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                AppendUtf8(out, cp);
                break;
            }
            default: out += e; break;  // \" \\ \/
        }
    }
    return true;
}

double JsonNumber(const std::string& obj, const char* key, double dflt) {
    const std::string pat = std::string("\"") + key + "\":";
    size_t p = obj.find(pat);
    if (p == std::string::npos) return dflt;
    return strtod(obj.c_str() + p + pat.size(), nullptr);
}
}  // namespace

std::vector<LyricLine> ParseLrc(const std::string& lrc) {
    std::vector<LyricLine> out;
    size_t pos = 0;
    while (pos < lrc.size()) {
        size_t eol = lrc.find('\n', pos);
        if (eol == std::string::npos) eol = lrc.size();
        const std::string line = lrc.substr(pos, eol - pos);
        pos = eol + 1;
        std::vector<int64_t> stamps;
        size_t i = 0;
        while (i < line.size() && line[i] == '[') {
            const size_t close = line.find(']', i);
            if (close == std::string::npos) break;
            int mm = 0;
            double ss = 0;
            if (sscanf_s(line.c_str() + i + 1, "%d:%lf", &mm, &ss) == 2) stamps.push_back((int64_t)(mm * 60000.0 + ss * 1000.0));
            i = close + 1;
        }
        if (stamps.empty()) continue;
        std::string text = line.substr(i);
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(text.begin());
        while (!text.empty() && (text.back() == ' ' || text.back() == '\r')) text.pop_back();
        if (text.empty()) continue;
        const std::wstring w = FromUtf8(text);
        for (int64_t ms : stamps) out.push_back({ms, w});
    }
    std::stable_sort(out.begin(), out.end(), [](const LyricLine& a, const LyricLine& b) { return a.ms < b.ms; });
    return out;
}

void FetchLyrics(HWND owner, uint64_t gen, const std::wstring& artistIn, const std::wstring& titleIn, int durSec) {
    std::thread([=] {
        auto* res = new LyricsResult;
        res->gen = gen;
        const std::wstring title = CleanTitle(titleIn);
        std::string a8 = ToUtf8(artistIn), t8 = ToUtf8(title), body, synced;
        bool plainOnly = false;
        // 1) exact match by artist + title + duration
        std::string q = "/api/get?artist_name=" + UrlEncode(a8) + "&track_name=" + UrlEncode(t8);
        if (durSec > 0) q += "&duration=" + std::to_string(durSec);
        if (HttpGet(FromUtf8(q), body)) {
            if (!JsonString(body, "syncedLyrics", synced) || synced.empty()) {
                synced.clear();
                std::string plain;
                plainOnly = JsonString(body, "plainLyrics", plain) && !plain.empty();
            }
        }
        // 2) search; take the synced result whose length is closest to ours
        if (synced.empty()) {
            std::string s = "/api/search?q=" + UrlEncode(a8.empty() ? t8 : a8 + " " + t8);
            if (HttpGet(FromUtf8(s), body)) {
                double bestDiff = 1e9;
                size_t at = 0;
                while ((at = body.find("{\"id\":", at)) != std::string::npos) {
                    size_t next = body.find("{\"id\":", at + 6);
                    const std::string obj = body.substr(at, next == std::string::npos ? std::string::npos : next - at);
                    at = next == std::string::npos ? body.size() : next;
                    std::string sl;
                    if (!JsonString(obj, "syncedLyrics", sl) || sl.empty()) continue;
                    const double d = JsonNumber(obj, "duration", -1.0);
                    const double diff = (durSec > 0 && d > 0) ? std::fabs(d - durSec) : 0.0;
                    if (durSec > 0 && d > 0 && diff > 8.0) continue;  // a different recording
                    if (diff < bestDiff) { bestDiff = diff; synced = sl; }
                }
            }
        }
        if (!synced.empty()) {
            res->lines = ParseLrc(synced);
            res->state = res->lines.empty() ? LyricsState::NotFound : LyricsState::Ready;
        } else {
            res->state = plainOnly ? LyricsState::Unsynced : LyricsState::NotFound;
        }
        if (!PostMessageW(owner, WM_LYRICS, 0, (LPARAM)res)) delete res;
    }).detach();
}
