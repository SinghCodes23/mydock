#include "ContextGuard.h"

#include <shellapi.h>
#include <shlobj.h>

#include "Util.h"

namespace mydock {
namespace {
ContextGuard* g_self = nullptr;

std::wstring ExeNameOf(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return {};
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t buf[MAX_PATH * 2];
    DWORD n = (DWORD)std::size(buf);
    std::wstring r;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) {
        const wchar_t* base = wcsrchr(buf, L'\\');
        r = ToLower(base ? base + 1 : buf);
    }
    CloseHandle(p);
    return r;
}

QUERY_USER_NOTIFICATION_STATE QueryState() {
    QUERY_USER_NOTIFICATION_STATE s = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&s))) s = QUNS_ACCEPTS_NOTIFICATIONS;
    return s;
}

bool StateMeansDnd(QUERY_USER_NOTIFICATION_STATE s) {
    switch (s) {
        case QUNS_BUSY:                      // fullscreen app / presentation settings
        case QUNS_RUNNING_D3D_FULL_SCREEN:   // exclusive fullscreen game
        case QUNS_PRESENTATION_MODE:         // presentation mode
        case QUNS_QUIET_TIME:                // Focus Assist (priority / alarms only)
        case QUNS_NOT_PRESENT:               // locked / screensaver
            return true;
        default:
            return false;
    }
}
}  // namespace

// ------------------------------------------------------------------ lifecycle
bool ContextGuard::Start(Callback cb) {
    if (started_) return true;
    cb_ = std::move(cb);
    g_self = this;
    const DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    fgHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                              WinEventProc, 0, 0, flags);
    minHook_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
                               WinEventProc, 0, 0, flags);
    if (!fgHook_) {
        Stop();
        return false;
    }
    started_ = true;
    fg_ = GetForegroundWindow();
    RehookLocation();
    Reevaluate();
    return true;
}

void ContextGuard::Stop() {
    if (fgHook_) UnhookWinEvent(fgHook_);
    if (minHook_) UnhookWinEvent(minHook_);
    if (locHook_) UnhookWinEvent(locHook_);
    fgHook_ = minHook_ = locHook_ = nullptr;
    if (timer_) KillTimer(nullptr, timer_);
    timer_ = 0;
    started_ = false;
    if (g_self == this) g_self = nullptr;
}

void ContextGuard::ApplyConfig(const Config& c) {
    gameDormantMode_ = c.gameDormantMode;
    browsers_ = c.browserExes;
    media_ = c.mediaExes;
    games_ = c.gameExes;
    if (started_) Reevaluate();
}

// ------------------------------------------------------------------ events
void CALLBACK ContextGuard::WinEventProc(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG idObject, LONG,
                                         DWORD, DWORD) {
    ContextGuard* g = g_self;
    if (!g) return;
    switch (ev) {
        case EVENT_SYSTEM_FOREGROUND:
            g->OnForeground();
            break;
        case EVENT_SYSTEM_MINIMIZESTART:
        case EVENT_SYSTEM_MINIMIZEEND:
            g->Schedule(80);
            break;
        case EVENT_OBJECT_LOCATIONCHANGE:
            // The hook is scoped to the foreground process; only its top-level window matters.
            if (idObject == OBJID_WINDOW && hwnd && hwnd == g->fg_) g->Schedule(150);
            break;
        default:
            break;
    }
}

void CALLBACK ContextGuard::TimerProc(HWND, UINT, UINT_PTR id, DWORD) {
    KillTimer(nullptr, id);
    ContextGuard* g = g_self;
    if (!g) return;
    g->timer_ = 0;
    g->Reevaluate();
}

void ContextGuard::OnForeground() {
    fg_ = GetForegroundWindow();
    RehookLocation();
    Reevaluate();   // react immediately...
    Schedule(500);  // ...and once more after the window finished switching to fullscreen
}

void ContextGuard::Schedule(UINT ms) {
    if (timer_) KillTimer(nullptr, timer_);
    timer_ = SetTimer(nullptr, 0, ms, TimerProc);
}

void ContextGuard::RehookLocation() {
    if (locHook_) UnhookWinEvent(locHook_);
    locHook_ = nullptr;
    if (!fg_) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg_, &pid);
    if (!pid || pid == GetCurrentProcessId()) return;
    locHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                               WinEventProc, pid, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

// ------------------------------------------------------------------ evaluation
void ContextGuard::Reevaluate() {
    GuardState s = Compute();
    if (s != state_) {
        state_ = s;
        if (cb_) cb_(state_);
    }
}

bool ContextGuard::QueryDndNow() {
    return StateMeansDnd(QueryState());
}

GuardState ContextGuard::Compute() {
    HWND fg = GetForegroundWindow();
    if (!fg) return state_;  // transient during a switch
    fg_ = fg;

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return state_;  // our own popup menu etc.

    const QUERY_USER_NOTIFICATION_STATE quns = QueryState();
    const std::wstring exe = ExeNameOf(fg);

    const bool isBrowser = ContainsNoCase(browsers_, exe);
    const bool isMedia = ContainsNoCase(media_, exe);
    const bool isShell = (exe == L"explorer.exe");  // desktop, task view, taskbar
    const bool isListedGame = ContainsNoCase(games_, exe);
    // A running slide show (PowerPoint's "screenClass" window, windowed or full) must never have a pill over it.
    bool isSlideShow = false;
    if (exe == L"powerpnt.exe") {
        wchar_t cls[64] = {};
        GetClassNameW(fg, cls, (int)std::size(cls));
        isSlideShow = wcscmp(cls, L"screenClass") == 0;
    }

    // "Covers the whole monitor" test. Maximised normal windows keep WS_CAPTION and leave the
    // taskbar visible, so they never qualify; borderless/exclusive fullscreen windows do.
    bool covers = false;
    if (!isShell && IsWindowVisible(fg) && !IsIconic(fg)) {
        RECT wr{};
        MONITORINFO mi{sizeof(mi)};
        HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        if (GetWindowRect(fg, &wr) && GetMonitorInfoW(mon, &mi)) {
            covers = wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top &&
                     wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
        }
        const LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
        const bool hasCaption = (style & WS_CAPTION) == WS_CAPTION;
        const bool shellSaysFullscreen = quns == QUNS_BUSY || quns == QUNS_RUNNING_D3D_FULL_SCREEN ||
                                         quns == QUNS_PRESENTATION_MODE;
        covers = covers && (!hasCaption || shellSaysFullscreen);
        // A maximised window (Windows Settings, Explorer, any app with its taskbar auto-hidden) is not fullscreen: only the shell,
        // or a borderless window that is not "zoomed", counts. This is what made the pill vanish in Settings.
        if (covers && !shellSaysFullscreen) {
            wchar_t cls[64] = {};
            GetClassNameW(fg, cls, (int)std::size(cls));
            if (IsZoomed(fg) || wcscmp(cls, L"ApplicationFrameWindow") == 0 || wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
                wcscmp(cls, L"CabinetWClass") == 0)
                covers = false;
        }
    }

    GuardState out;
    out.dnd = StateMeansDnd(quns);

    const bool d3dFullscreen = quns == QUNS_RUNNING_D3D_FULL_SCREEN && !isBrowser && !isMedia && !isShell;
    bool unlistedFullscreenApp = covers && !isBrowser && !isMedia;
    // A window that merely passes through a fullscreen-sized state while switching must not blank the pill: an unlisted app has to
    // stay fullscreen for ~0.45 s before it counts (listed games and real D3D fullscreen react at once).
    if (unlistedFullscreenApp && !isListedGame && !d3dFullscreen) {
        const ULONGLONG now = GetTickCount64();
        if (coverWnd_ != fg) { coverWnd_ = fg; coverSince_ = now; }
        if (now - coverSince_ < 450) {
            unlistedFullscreenApp = false;
            Schedule(520);
        }
    } else if (!unlistedFullscreenApp) {
        coverWnd_ = nullptr;
    }

    if (isSlideShow || quns == QUNS_PRESENTATION_MODE) {
        out.mode = ContextMode::Dormant;
        out.dnd = true;
    } else if (gameDormantMode_ && (isListedGame || d3dFullscreen || unlistedFullscreenApp)) {
        out.mode = ContextMode::Dormant;
        out.dnd = true;  // notifications are always suppressed while dormant
    } else if (covers && (isBrowser || isMedia)) {
        out.mode = ContextMode::FullscreenVideo;
    } else if (isBrowser) {
        out.mode = ContextMode::BrowserClickThrough;
    } else {
        out.mode = ContextMode::Normal;
    }
    return out;
}

}  // namespace mydock
