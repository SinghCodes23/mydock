#pragma once
// Reads the toast notifications other apps post (Windows.UI.Notifications.Management.UserNotificationListener).
// Needs a package identity (see package/README.md). Without one, or without the user's permission, it just stays off.
// Message text is only ever passed to the window in memory; it is never logged or written to disk.
#include <windows.h>

#include <atomic>
#include <string>
#include <thread>

namespace mydock {

struct NotifMsg {  // heap-allocated, ownership passes to the receiver of the window message
    std::wstring app, title, body, target;  // target = shell:AppsFolder\<AUMID> (click opens the app)
    uint32_t id = 0;       // Windows' id for this notification (to match a later dismissal)
    bool silent = false;   // was already waiting when mydock started: list it, already read, no banner
    bool removed = false;  // true: the user cleared it in Windows (only `id` is set)
};

class NotifListener {
public:
    enum class State { Off, NoIdentity, Denied, Failed, On };
    ~NotifListener() { Stop(); }
    void Start(HWND hwnd, UINT msg);
    void Stop();
    void Restart() { Stop(); if (hwnd_) Start(hwnd_, msg_); }  // after sleep / a Windows update the subscription can go stale
    State GetState() const { return state_.load(); }
    static void Dismiss(uint32_t id);  // clears it in Windows' notification centre too (fire and forget)

private:
    void Run(HWND hwnd, UINT msg);
    bool RunOnce(HWND hwnd, UINT msg);  // true = finished for good, false = failed (worth retrying)
    HWND hwnd_ = nullptr;
    UINT msg_ = 0;
    std::thread th_;
    HANDLE stop_ = nullptr;
    std::atomic<State> state_{State::Off};
};

}  // namespace mydock
