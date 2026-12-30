#include "platform/HttpClient.hpp"

#include "core/LyricsParser.hpp"
#include "core/Version.hpp"

#include <curl/curl.h>

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace mydock::linux_app {

namespace {

std::mutex g_curlInitMutex;
int g_curlRefCount = 0;

void AcquireCurlGlobal() {
    std::lock_guard<std::mutex> lock(g_curlInitMutex);
    if (g_curlRefCount == 0) {
        (void)curl_global_init(CURL_GLOBAL_DEFAULT);
    }
    ++g_curlRefCount;
}

void ReleaseCurlGlobal() {
    std::lock_guard<std::mutex> lock(g_curlInitMutex);
    if (g_curlRefCount > 0 && --g_curlRefCount == 0) {
        curl_global_cleanup();
    }
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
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

std::string UnescapeJsonString(std::string_view json, size_t& pos) {
    // Expects json[pos] == '"'
    std::string out;
    if (pos >= json.size() || json[pos] != '"') return out;
    ++pos;
    while (pos < json.size()) {
        const char c = json[pos++];
        if (c == '"') break;
        if (c == '\\' && pos < json.size()) {
            const char e = json[pos++];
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
                    if (ParseHex4(json, pos, cp)) {
                        pos += 4;
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= json.size() &&
                            json[pos] == '\\' && json[pos + 1] == 'u') {
                            uint32_t lo = 0;
                            if (ParseHex4(json, pos + 2, lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                                pos += 6;
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            }
                        }
                        AppendUtf8(out, cp);
                    }
                    break;
                }
                default:
                    out.push_back(e);
                    break;
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string DefaultUserAgent() {
    return std::string("mydock/") + kVersion + " (+https://github.com/" + kRepoOwner + "/" + kRepoName + ")";
}

int CurlProgressCallback(void* clientp,
                         curl_off_t /*dltotal*/,
                         curl_off_t /*dlnow*/,
                         curl_off_t /*ultotal*/,
                         curl_off_t /*ulnow*/) {
    auto* stop = static_cast<const std::atomic<bool>*>(clientp);
    return (stop && stop->load()) ? 1 : 0;
}

}  // namespace

HttpClient::HttpClient() {
    AcquireCurlGlobal();
    worker_ = std::thread([this] { WorkerLoop(); });
}

HttpClient::~HttpClient() {
    Shutdown();
    ReleaseCurlGlobal();
}

void HttpClient::Shutdown() {
    bool expected = false;
    if (!stop_.compare_exchange_strong(expected, true)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void HttpClient::WorkerLoop() {
    while (true) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stop_.load() || !queue_.empty(); });
            if (stop_.load()) return;
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        if (task.fn && !stop_.load()) {
            task.fn();
        }
    }
}

size_t HttpClient::WriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t total = size * nmemb;
    auto* body = static_cast<std::string*>(userdata);
    constexpr size_t kMaxBodyBytes = 4 * 1024 * 1024;
    if (body->size() + total > kMaxBodyBytes) {
        return 0;
    }
    body->append(ptr, total);
    return total;
}

HttpResponse HttpClient::PerformGet(const std::string& url,
                                    int timeoutSec,
                                    const std::vector<std::string>& headers) const {
    HttpResponse res;
    if (stop_.load()) {
        res.error = "cancelled";
        return res;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init failed";
        return res;
    }

    const std::string ua = DefaultUserAgent();
    struct curl_slist* headerList = nullptr;
    for (const auto& h : headers) {
        headerList = curl_slist_append(headerList, h.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeoutSec > 0 ? timeoutSec : 8));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, ua.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &HttpClient::WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &res.body);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &CurlProgressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(&stop_));
    if (headerList) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    }

    const CURLcode code = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.statusCode);
    if (headerList) {
        curl_slist_free_all(headerList);
    }
    curl_easy_cleanup(curl);

    if (code != CURLE_OK) {
        res.error = curl_easy_strerror(code);
        return res;
    }
    res.ok = (res.statusCode >= 200 && res.statusCode < 300);
    if (!res.ok && res.error.empty()) {
        res.error = "HTTP " + std::to_string(res.statusCode);
    }
    return res;
}

void HttpClient::GetAsync(std::string url,
                          std::function<void(HttpResponse)> cb,
                          int timeoutSec,
                          std::vector<std::string> headers) {
    if (stop_.load()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Keep queue bounded if user skips tracks rapidly.
        if (queue_.size() > 8) {
            queue_.pop_front();
        }
        queue_.push_back(Task{[this, url = std::move(url), timeoutSec, headers = std::move(headers), cb = std::move(cb)]() mutable {
            HttpResponse res = PerformGet(url, timeoutSec, headers);
            if (!stop_.load() && cb) {
                cb(std::move(res));
            }
        }});
    }
    cv_.notify_one();
}

std::string HttpClient::ExtractJsonString(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string_view::npos) {
        pos += needle.size();
        while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
        if (pos >= json.size() || json[pos] != ':') continue;
        ++pos;
        while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
        if (pos >= json.size()) return {};
        if (json[pos] == '"') {
            return UnescapeJsonString(json, pos);
        }
        // null or non-string value
        return {};
    }
    return {};
}

void HttpClient::FetchLyricsAsync(std::string artist,
                                  std::string title,
                                  int durationSec,
                                  std::function<void(std::string lrc, bool synced, bool ok)> cb) {
    if (stop_.load() || title.empty()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.size() > 4) {
            queue_.pop_front();
        }
        queue_.push_back(Task{[this, artist = std::move(artist), title = std::move(title), durationSec, cb = std::move(cb)]() mutable {
            const std::vector<std::string> headers = {"Accept: application/json"};
            const std::string cleanTitle = CleanTrackTitle(title);
            const std::string getUrl = BuildLrclibGetUrl(artist, cleanTitle, durationSec);
            HttpResponse res = PerformGet(getUrl, 8, headers);
            if (stop_.load()) return;

            std::string lyrics;
            bool synced = false;
            if (res.ok && PickBestLrclibResult(res.body, durationSec, lyrics, synced)) {
                if (cb) cb(std::move(lyrics), synced, true);
                return;
            }

            const std::string query = artist.empty() ? cleanTitle : (artist + " " + cleanTitle);
            const std::string searchUrl = BuildLrclibSearchUrl(query);
            res = PerformGet(searchUrl, 8, headers);
            if (stop_.load()) return;

            if (res.ok && PickBestLrclibResult(res.body, durationSec, lyrics, synced)) {
                if (cb) cb(std::move(lyrics), synced, true);
                return;
            }
            if (cb) cb({}, false, false);
        }});
    }
    cv_.notify_one();
}

void HttpClient::DownloadToFileAsync(std::string url,
                                     std::string destPath,
                                     std::function<void(bool ok)> cb,
                                     int timeoutSec) {
    if (stop_.load() || destPath.empty() ||
        (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)) {
        if (cb && !stop_.load()) cb(false);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.size() > 8) {
            queue_.pop_front();
        }
        queue_.push_back(Task{[this,
                               url = std::move(url),
                               destPath = std::move(destPath),
                               timeoutSec,
                               cb = std::move(cb)]() mutable {
            HttpResponse res = PerformGet(url, timeoutSec, {});
            if (stop_.load()) return;
            bool ok = false;
            if (res.ok && !res.body.empty()) {
                namespace fs = std::filesystem;
                std::error_code ec;
                const fs::path dest(destPath);
                if (dest.has_parent_path()) {
                    fs::create_directories(dest.parent_path(), ec);
                }
                const fs::path tmpPath = destPath + ".tmp." + std::to_string(::getpid());
                {
                    std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
                    if (out) {
                        out.write(res.body.data(), static_cast<std::streamsize>(res.body.size()));
                        out.flush();
                        ok = out.good();
                    }
                }
                if (ok) {
                    fs::rename(tmpPath, dest, ec);
                    if (ec) {
                        ok = false;
                        fs::remove(tmpPath, ec);
                    }
                } else {
                    fs::remove(tmpPath, ec);
                }
            }
            if (!stop_.load() && cb) {
                cb(ok);
            }
        }});
    }
    cv_.notify_one();
}

void HttpClient::CheckLatestReleaseAsync(std::function<void(ReleaseInfo)> cb) {
    const std::string url = std::string("https://api.github.com/repos/") + kRepoOwner + "/" +
                            kRepoName + "/releases/latest";
    GetAsync(url,
             [cb = std::move(cb)](HttpResponse res) mutable {
                 ReleaseInfo info;
                 if (!res.ok) {
                     info.error = res.error;
                     if (cb) cb(std::move(info));
                     return;
                 }
                 info.tagName = ExtractJsonString(res.body, "tag_name");
                 info.htmlUrl = ExtractJsonString(res.body, "html_url");
                 if (info.htmlUrl.rfind("https://", 0) != 0 ||
                     info.htmlUrl.find("/releases/") == std::string::npos) {
                     info.htmlUrl = kReleasesUrl;
                 }
                 info.ok = !info.tagName.empty();
                 if (!info.ok) {
                     info.error = "missing tag_name";
                 }
                 if (cb) cb(std::move(info));
             },
             8,
             {"Accept: application/vnd.github+json"});
}

}  // namespace mydock::linux_app
