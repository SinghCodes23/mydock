// mydock - Phase 1: notch window, spring physics, context guard, edge drop strip.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

#include <ole2.h>
#include <shellscalingapi.h>

#include "Config.h"
#include "ContextGuard.h"
#include "FileShelf.h"
#include "NotchWindow.h"
#include "Util.h"

using namespace mydock;

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Single instance.
    HANDLE singleton = CreateMutexW(nullptr, TRUE, L"Local\\MyDockSingleton");
    if (!singleton || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    {   // remove files older versions left behind (logs); mydock keeps nothing but settings
        const std::wstring cp = Config::Path();
        const size_t sl = cp.find_last_of(L'\\');
        const std::wstring d = sl == std::wstring::npos ? L"" : cp.substr(0, sl + 1);
        DeleteFileW((d + L"start_log.txt").c_str());
        DeleteFileW((d + L"control_launch.txt").c_str());
    }

    // OLE (STA) is required for RegisterDragDrop.
    if (FAILED(OleInitialize(nullptr))) return 1;

    int exitCode = 0;
    {
        FileShelf::PurgeStaleTemp();  // leftovers (zips / snips) from a crashed session
        Config cfg;
        cfg.Load();

        // Auto-reset named events shared with mydock_control.exe (it calls SetEvent).
        HANDLE cfgEvent = CreateEventW(nullptr, FALSE, FALSE, kConfigEventName);
        HANDLE quitEvent = CreateEventW(nullptr, FALSE, FALSE, L"Local\\MyDockQuit");

        NotchWindow notch;
        ContextGuard guard;
        if (!notch.Create(hi, cfg)) {
            MessageBoxW(nullptr, L"mydock could not create its window (Direct3D / DirectComposition unavailable?).",
                        L"mydock", MB_OK | MB_ICONERROR);
            exitCode = 2;
        } else {
            guard.ApplyConfig(cfg);
            guard.Start([&notch](const GuardState& s) { notch.ApplyGuard(s); });

            HANDLE handles[2] = {cfgEvent, quitEvent};
            const DWORD count = quitEvent ? 2 : 1;
            bool running = true;
            // Fully event-driven: the thread sleeps in this wait until a window message, a
            // config pulse or a quit pulse arrives. Nothing here ever polls.
            while (running) {
                const DWORD r = MsgWaitForMultipleObjectsEx(count, handles, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                if (r == WAIT_OBJECT_0) {
                    Config next = cfg;
                    if (next.Load()) {  // atomic file replace on the writer side; keep old cfg if unreadable
                        cfg = std::move(next);
                        notch.ApplyConfig(cfg);
                        guard.ApplyConfig(cfg);
                    }
                } else if (count == 2 && r == WAIT_OBJECT_0 + 1) {
                    running = false;
                } else if (r == WAIT_OBJECT_0 + count) {
                    MSG msg;
                    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                        if (msg.message == WM_QUIT) { running = false; break; }
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                } else {
                    break;  // wait failed
                }
            }
            guard.Stop();
        }
        notch.Destroy();
        if (cfgEvent) CloseHandle(cfgEvent);
        if (quitEvent) CloseHandle(quitEvent);
    }

    OleUninitialize();
    CloseHandle(singleton);
    return exitCode;
}
