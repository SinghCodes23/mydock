// Notification listener spike: can a plain exe, given a sparse-package identity, read the toasts other apps post?
// Prints package identity, the permission result, then every new notification (app, title, body) as it appears.
// Throw-away test, not part of mydock.exe.
#include <windows.h>
#include <appmodel.h>
#include <fcntl.h>
#include <io.h>

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>

#include <cstdio>
#include <set>
#include <string>

using namespace winrt;
using namespace Windows::UI::Notifications;
using namespace Windows::UI::Notifications::Management;
using Windows::Foundation::AsyncStatus;

template <class Op>
static auto Wait(Op const& op) {  // keeps the message loop alive: the permission prompt needs it
    while (op.Status() == AsyncStatus::Started) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(15);
    }
    return op.GetResults();
}

int wmain() {
    _setmode(_fileno(stdout), _O_U16TEXT);
    init_apartment(apartment_type::single_threaded);

    UINT32 len = 0;
    const LONG pk = GetCurrentPackageFullName(&len, nullptr);
    if (pk == APPMODEL_ERROR_NO_PACKAGE) {
        wprintf(L"[identity] NONE. The sparse package is not registered for this exe (run register.ps1, then start the exe it prints).\n");
    } else {
        std::wstring name(len, L'\0');
        GetCurrentPackageFullName(&len, name.data());
        wprintf(L"[identity] %s\n", name.c_str());
    }

    UserNotificationListener listener{nullptr};
    try {
        listener = UserNotificationListener::Current();
        const auto status = Wait(listener.RequestAccessAsync());
        wprintf(L"[access] %s\n", status == UserNotificationListenerAccessStatus::Allowed  ? L"Allowed"
                                  : status == UserNotificationListenerAccessStatus::Denied ? L"Denied (Settings > Privacy & security > Notifications)"
                                                                                           : L"Unspecified");
        if (status != UserNotificationListenerAccessStatus::Allowed) {
            wprintf(L"Press Enter to quit.\n");
            getchar();
            return 1;
        }
    } catch (hresult_error const& e) {
        wprintf(L"[access] failed: 0x%08X %s\n", (unsigned)e.code().value, e.message().c_str());
        wprintf(L"Press Enter to quit.\n");
        getchar();
        return 1;
    }

    try {  // event-driven delivery works only for some configurations: report whether it does here
        listener.NotificationChanged([](UserNotificationListener const&, UserNotificationChangedEventArgs const& a) {
            wprintf(L"[event] NotificationChanged kind=%d id=%u\n", (int)a.ChangeKind(), a.UserNotificationId());
        });
        wprintf(L"[event] NotificationChanged registered\n");
    } catch (hresult_error const& e) {
        wprintf(L"[event] not available: 0x%08X (polling instead)\n", (unsigned)e.code().value);
    }

    wprintf(L"Listening. Trigger a notification (Phone Link, a chat app, an HP app...). Ctrl+C to quit.\n\n");
    std::set<uint32_t> seen;
    for (;;) {
        try {
            const auto list = Wait(listener.GetNotificationsAsync(NotificationKinds::Toast));
            for (auto const& n : list) {
                if (!seen.insert(n.Id()).second) continue;
                std::wstring app = L"?", title, body;
                try { app = n.AppInfo().DisplayInfo().DisplayName().c_str(); } catch (...) {}
                try {
                    const auto binding = n.Notification().Visual().GetBinding(KnownNotificationBindings::ToastGeneric());
                    if (binding) {
                        int i = 0;
                        for (auto const& t : binding.GetTextElements()) {
                            if (i == 0) title = t.Text().c_str();
                            else { if (!body.empty()) body += L" / "; body += t.Text().c_str(); }
                            ++i;
                        }
                    }
                } catch (...) {}
                wprintf(L"[toast #%u] %s | %s | %s\n", n.Id(), app.c_str(), title.c_str(), body.c_str());
            }
        } catch (hresult_error const& e) {
            wprintf(L"[poll] failed: 0x%08X %s\n", (unsigned)e.code().value, e.message().c_str());
        }
        for (int i = 0; i < 100; ++i) {  // 1.5 s, still pumping messages
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            Sleep(15);
        }
    }
}
