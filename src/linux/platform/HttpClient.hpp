#pragma once
// Async libcurl HTTP client for LRCLIB lyrics lookup and GitHub release checks.
// Callbacks fire on the internal worker thread; callers must marshal UI updates
// to the GTK main loop (e.g. via g_idle_add_full).

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace mydock::linux_app {

struct HttpResponse {
    bool ok = false;
    long statusCode = 0;
    std::string body;
    std::string error;
};

struct ReleaseInfo {
    bool ok = false;
    std::string tagName;
    std::string htmlUrl;
    std::string error;
};

class HttpClient {
public:
    HttpClient();
    ~HttpClient();

    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    void Shutdown();

    void GetAsync(std::string url,
                  std::function<void(HttpResponse)> cb,
                  int timeoutSec = 8,
                  std::vector<std::string> headers = {});

    // Queries LRCLIB get endpoint, falling back to search if needed.
    // Callback receives (lyricsText, isSyncedLrc, foundOk).
    void FetchLyricsAsync(std::string artist,
                          std::string title,
                          int durationSec,
                          std::function<void(std::string lrc, bool synced, bool ok)> cb);

    // Downloads an HTTP/HTTPS URL (bounded size, HTTP 2xx only) atomically to destPath.
    // Callback receives true on success.
    void DownloadToFileAsync(std::string url,
                             std::string destPath,
                             std::function<void(bool ok)> cb,
                             int timeoutSec = 8);

    // Checks GitHub latest release API for repo owner/name in core/Version.hpp.
    void CheckLatestReleaseAsync(std::function<void(ReleaseInfo)> cb);

    // Small standalone JSON string-field extractor (handles escapes and \uXXXX).
    static std::string ExtractJsonString(std::string_view json, std::string_view key);

private:
    struct Task {
        std::function<void()> fn;
    };

    HttpResponse PerformGet(const std::string& url,
                            int timeoutSec,
                            const std::vector<std::string>& headers) const;
    void WorkerLoop();

    static size_t WriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata);

    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> queue_;
    std::thread worker_;
};

}  // namespace mydock::linux_app
