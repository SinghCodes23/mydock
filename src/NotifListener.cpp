#include "NotifListener.h"

#include <appmodel.h>

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.Notifications.h>

namespace mydock {

using namespace winrt;
using namespace Windows::UI::Notifications;
using namespace Windows::UI::Notifications::Management;
using Windows::Foundation::AsyncStatus;

void NotifListener::Start(HWND hwnd, UINT msg) {
    if (th_.joinable()) return;
    hwnd_ = hwnd;
    msg_ = msg;
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    th_ = std::thread([this, hwnd, msg] { Run(hwnd, msg); });
}

void NotifListener::Stop() {
    if (!th_.joinable()) return;
    SetEvent(stop_);
    th_.join();
    CloseHandle(stop_);
    stop_ = nullptr;
    state_ = State::Off;
}

void NotifListener::Dismiss(uint32_t id) {
    if (!id) return;
    std::thread([id] {
        try {
            init_apartment(apartment_type::multi_threaded);
            UserNotificationListener::Current().RemoveNotification(id);
        } catch (...) {}
    }).detach();
}

static void Pump(HANDLE stop, DWORD ms) {  // sleeps while delivering window messages (the apartment is single-threaded)
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= end) return;
        if (MsgWaitForMultipleObjectsEx(1, &stop, (DWORD)(end - now), QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0) return;
    }
}

void NotifListener::Run(HWND hwnd, UINT msg) {
    try {
        init_apartment(apartment_type::single_threaded);
    } catch (...) {
        state_ = State::Failed;
        return;
    }
    // A failed start is retried (30 s apart, a few times) instead of staying off until the next launch.
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (RunOnce(hwnd, msg)) return;
        state_ = State::Failed;
        if (WaitForSingleObject(stop_, 30000) == WAIT_OBJECT_0) return;
    }
}

bool NotifListener::RunOnce(HWND hwnd, UINT msg) {
    UINT32 len = 0;
    if (GetCurrentPackageFullName(&len, nullptr) == APPMODEL_ERROR_NO_PACKAGE) {
        state_ = State::NoIdentity;
        return true;
    }
    try {
        auto listener = UserNotificationListener::Current();
        auto op = listener.RequestAccessAsync();
        while (op.Status() == AsyncStatus::Started) {  // the permission prompt needs this thread's messages
            Pump(stop_, 50);
            if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return true;
        }
        if (op.GetResults() != UserNotificationListenerAccessStatus::Allowed) {
            state_ = State::Denied;
            return true;
        }
        auto build = [](UserNotification const& n, uint32_t id) -> NotifMsg* {
            auto* m = new NotifMsg;
            m->id = id;
            try { m->app = n.AppInfo().DisplayInfo().DisplayName().c_str(); } catch (...) {}
            try {
                const std::wstring aumid = n.AppInfo().AppUserModelId().c_str();
                if (!aumid.empty()) m->target = L"shell:AppsFolder\\" + aumid;
            } catch (...) {}
            try {
                const auto binding = n.Notification().Visual().GetBinding(KnownNotificationBindings::ToastGeneric());
                if (binding) {
                    int i = 0;
                    for (auto const& t : binding.GetTextElements()) {
                        if (i == 0) m->title = t.Text().c_str();
                        else { if (!m->body.empty()) m->body += L" / "; m->body += t.Text().c_str(); }
                        ++i;
                    }
                }
            } catch (...) {}
            if (m->app.empty() && m->title.empty()) { delete m; return nullptr; }
            return m;
        };
        auto token = listener.NotificationChanged([hwnd, msg, build](UserNotificationListener const& l, UserNotificationChangedEventArgs const& a) {
            if (a.ChangeKind() == UserNotificationChangedKind::Removed) {  // cleared in Windows: tell the notch to drop it too
                auto* r = new NotifMsg;
                r->removed = true;
                r->id = a.UserNotificationId();
                if (!PostMessageW(hwnd, msg, 0, reinterpret_cast<LPARAM>(r))) delete r;
                return;
            }
            if (a.ChangeKind() != UserNotificationChangedKind::Added) return;
            try {
                const auto n = l.GetNotification(a.UserNotificationId());
                if (!n) return;
                NotifMsg* m = build(n, a.UserNotificationId());
                if (!m) return;
                if (!PostMessageW(hwnd, msg, 0, reinterpret_cast<LPARAM>(m))) delete m;
            } catch (...) {}
        });
        state_ = State::On;
        try {  // what is already waiting in Windows' notification centre arrives quietly (no banner), oldest first
            auto wop = listener.GetNotificationsAsync(NotificationKinds::Toast);
            while (wop.Status() == AsyncStatus::Started) {  // not .get(): that asserts on this STA thread
                Pump(stop_, 50);
                if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return true;
            }
            auto waiting = wop.GetResults();
            std::vector<NotifMsg*> old;
            for (auto const& n : waiting)
                if (NotifMsg* m = build(n, n.Id())) { m->silent = true; old.push_back(m); }
            if (old.size() > 20) { for (size_t i = 20; i < old.size(); ++i) delete old[i]; old.resize(20); }
            for (auto it = old.rbegin(); it != old.rend(); ++it)
                if (!PostMessageW(hwnd, msg, 0, reinterpret_cast<LPARAM>(*it))) delete *it;
        } catch (...) {}
        Pump(stop_, INFINITE);  // event-driven: asleep until a notification (or quit) arrives
        listener.NotificationChanged(token);
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace mydock
