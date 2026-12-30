#pragma once
// In-notch notification queue + DND timer + org.freedesktop.Notifications
// passive D-Bus monitor (via BecomeMonitor on a dedicated connection) and
// desktop notification sender fallback.

#include <gio/gio.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace mydock::linux_app {

struct NotifItem {
    uint32_t id = 0;
    uint32_t sourceReplacesId = 0;
    std::string appName;
    std::string appIcon;
    std::string summary;
    std::string body;
    int64_t epochSec = 0;
    int64_t receivedMonoUs = 0;
    int urgency = 1;  // 0=low, 1=normal, 2=critical
    bool muted = false;
    bool bellOnly = false;
    bool read = false;
};

class NotifDbus {
public:
    using OnNotifCallback = std::function<void(const NotifItem&)>;
    using OnChangedCallback = std::function<void()>;

    NotifDbus() = default;
    ~NotifDbus();

    NotifDbus(const NotifDbus&) = delete;
    NotifDbus& operator=(const NotifDbus&) = delete;

    void Start(bool listenEnabled, OnNotifCallback onNotif, OnChangedCallback onChanged);
    void Stop();

    void SetListenEnabled(bool enabled);
    void SetRules(const std::vector<std::string>& rules);

    void SetDnd(bool on, int minutes = 0);
    bool IsDnd() const;
    int64_t DndRemainingSec() const;

    void PushLocal(const std::string& appName,
                   const std::string& summary,
                   const std::string& body,
                   int urgency = 1);

    static bool SendDesktopNotification(const std::string& summary,
                                        const std::string& body,
                                        const std::string& icon = "mydock");

    const std::vector<NotifItem>& Items() const { return items_; }
    const NotifItem* ActiveBanner(int64_t nowMonoUs) const;
    void DismissBanner();
    void MarkAllRead();
    int UnreadCount() const;
    void Remove(uint32_t id);
    void Clear();

private:
    struct Rule {
        bool mute = false;
        bool bellOnly = false;
        int64_t untilEpoch = 0;  // 0 = forever
    };

    struct IncomingNotif {
        NotifDbus* self = nullptr;
        std::shared_ptr<std::atomic<bool>> alive;
        uint32_t replacesId = 0;
        std::string appName;
        std::string appIcon;
        std::string summary;
        std::string body;
        int urgency = 1;
    };

    struct MonitorCtx {
        NotifDbus* self = nullptr;
        std::shared_ptr<std::atomic<bool>> alive;
    };

    void StartMonitor();
    void StopMonitor();
    void IngestNotification(const std::string& appName,
                            const std::string& appIcon,
                            const std::string& summary,
                            const std::string& body,
                            int urgency,
                            uint32_t replacesId = 0);

    static GDBusMessage* OnMonitorFilter(GDBusConnection* conn,
                                         GDBusMessage* message,
                                         gboolean incoming,
                                         gpointer userData);
    static gboolean DispatchIncomingIdle(gpointer userData);
    static void OnMonitorConnectDone(GObject* source, GAsyncResult* res, gpointer userData);
    static void OnBecomeMonitorDone(GObject* source, GAsyncResult* res, gpointer userData);

    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(false);
    GDBusConnection* monConn_ = nullptr;
    GCancellable* cancellable_ = nullptr;
    guint filterId_ = 0;

    bool started_ = false;
    bool listenEnabled_ = true;
    bool dnd_ = false;
    int64_t dndUntilMonoUs_ = 0;  // 0 = indefinite while dnd_ is true
    uint32_t nextId_ = 1;
    uint32_t bannerDismissedId_ = 0;

    std::unordered_map<std::string, Rule> rules_;
    std::vector<NotifItem> items_;
    OnNotifCallback onNotif_;
    OnChangedCallback onChanged_;
};

}  // namespace mydock::linux_app
