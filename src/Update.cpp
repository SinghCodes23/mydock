#include "Update.h"

#include <winhttp.h>

#include <thread>

#include "Version.h"

namespace mydock {

namespace {

std::string Get() {
    std::string body;
    HINTERNET ses = WinHttpOpen(L"mydock-update-check", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return body;
    WinHttpSetTimeouts(ses, 5000, 5000, 6000, 8000);
    HINTERNET con = WinHttpConnect(ses, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", L"/repos/SinghCodes23/mydock/releases/latest", nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (req && WinHttpSendRequest(req, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD n = 0;
        char buf[4096];
        while (WinHttpReadData(req, buf, sizeof buf, &n) && n && body.size() < 200000) body.append(buf, n);
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return body;
}

// "v1.2.3" / "1.2" -> {1,2,3}
void Parts(const std::wstring& s, int out[3]) {
    out[0] = out[1] = out[2] = 0;
    int idx = 0;
    for (size_t i = 0; i < s.size() && idx < 3; ++i) {
        if (iswdigit(s[i])) out[idx] = out[idx] * 10 + (s[i] - L'0');
        else if (s[i] == L'.') ++idx;
        else if (s[i] == L'v' || s[i] == L'V') continue;
        else break;  // "-beta" etc.: stop
    }
}

}  // namespace

bool IsNewerVersion(const std::wstring& latestTag) {
    int a[3], b[3];
    Parts(latestTag, a);
    Parts(kVersion, b);
    for (int i = 0; i < 3; ++i) if (a[i] != b[i]) return a[i] > b[i];
    return false;
}

void UpdateCheckAsync(HWND hwnd, UINT msg) {
    std::thread([=] {
        const std::string body = Get();
        std::wstring tag;
        const std::string key = "\"tag_name\"";
        size_t p = body.find(key);
        if (p != std::string::npos) {
            p = body.find('"', p + key.size());  // the colon is skipped: the next quote opens the value
            const size_t e = p == std::string::npos ? p : body.find('"', p + 1);
            if (e != std::string::npos) for (size_t i = p + 1; i < e; ++i) tag += (wchar_t)(unsigned char)body[i];
        }
        PostMessageW(hwnd, msg, tag.empty() ? 0 : 1, (LPARAM) new std::wstring(tag));
    }).detach();
}

}  // namespace mydock
