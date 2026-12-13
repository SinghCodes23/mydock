#pragma once
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "Config.h"
#include "Types.h"

namespace mydock {

// Watches the foreground window (event-driven, SetWinEventHook) and classifies it:
//   Normal / BrowserClickThrough / FullscreenVideo / Dormant (+ a DND flag).
// No polling: re-evaluation happens only on foreground / minimize events, on location
// changes of the foreground process, and on short one-shot settle timers.
class ContextGuard {
public:
    using Callback = std::function<void(const GuardState&)>;

    ContextGuard() = default;
    ~ContextGuard() { Stop(); }
    ContextGuard(const ContextGuard&) = delete;
    ContextGuard& operator=(const ContextGuard&) = delete;

    bool Start(Callback cb);
    void Stop();
    void ApplyConfig(const Config& cfg);
    void Reevaluate();

    const GuardState& State() const { return state_; }

    // Live Focus Assist / presentation / fullscreen check. Later phases call this right
    // before showing a notification banner so DND is honoured without any polling.
    static bool QueryDndNow();

private:
    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG idObject,
                                      LONG idChild, DWORD thread, DWORD time);
    static void CALLBACK TimerProc(HWND, UINT, UINT_PTR id, DWORD);

    void OnForeground();
    void Schedule(UINT ms);
    void RehookLocation();
    GuardState Compute();

    Callback cb_;
    GuardState state_;
    bool started_ = false;

    HWINEVENTHOOK fgHook_ = nullptr;
    HWINEVENTHOOK minHook_ = nullptr;
    HWINEVENTHOOK locHook_ = nullptr;
    UINT_PTR timer_ = 0;
    HWND fg_ = nullptr;
    HWND coverWnd_ = nullptr;      // an unlisted fullscreen-sized window we are waiting to confirm
    ULONGLONG coverSince_ = 0;

    // config snapshot
    bool gameDormantMode_ = true;
    std::vector<std::wstring> browsers_, media_, games_;
};

}  // namespace mydock
