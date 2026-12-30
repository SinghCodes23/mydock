#include "platform/NotifDbus.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace mydock::linux_app {

namespace {

constexpr size_t kMaxNotifs = 50;
constexpr int64_t kBannerDurationUs = 5500LL * 1000LL;

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string StripMarkupLite(std::string s) {
    std::string out;
    out.reserve(s.size());
    bool inTag = false;
    for (char c : s) {
        if (c == '<') {
            inTag = true;
            continue;
        }
        if (c == '>' && inTag) {
            inTag = false;
            continue;
        }
        if (!inTag) out.push_back(c);
    }
    return out;
}

}  // namespace

NotifDbus::~NotifDbus() {
    Stop();
}

void NotifDbus::Start(bool listenEnabled, OnNotifCallback onNotif, OnChangedCallback onChanged) {
    if (started_) return;
    started_ = true;
    alive_ = std::make_shared<std::atomic<bool>>(true);
    listenEnabled_ = listenEnabled;
    onNotif_ = std::move(onNotif);
    onChanged_ = std::move(onChanged);
    if (listenEnabled_) {
        StartMonitor();
    }
}

void NotifDbus::Stop() {
    if (!started_) return;
    started_ = false;
    if (alive_) alive_->store(false);
    StopMonitor();
    onNotif_ = nullptr;
    onChanged_ = nullptr;
}

void NotifDbus::SetListenEnabled(bool enabled) {
    if (listenEnabled_ == enabled) return;
    listenEnabled_ = enabled;
    if (!started_) return;
    if (listenEnabled_) {
        StartMonitor();
    } else {
        StopMonitor();
    }
}

void NotifDbus::SetRules(const std::vector<std::string>& rules) {
    rules_.clear();
    for (const auto& entry : rules) {
        const size_t eq = entry.find('=');
        if (eq == std::string::npos) continue;
        std::string app = ToLowerAscii(entry.substr(0, eq));
        std::string val = ToLowerAscii(entry.substr(eq + 1));
        Rule rule;
        const size_t at = val.find('@');
        if (at != std::string::npos) {
            rule.untilEpoch = std::atoll(val.substr(at + 1).c_str());
            val.resize(at);
        }
        if (val == "mute") {
            rule.mute = true;
        } else if (val == "bell") {
            rule.bellOnly = true;
        }
        if (!app.empty()) {
            rules_[app] = rule;
        }
    }
}

void NotifDbus::StartMonitor() {
    if (monConn_ || cancellable_) return;
    cancellable_ = g_cancellable_new();
    GError* err = nullptr;
    gchar* addr = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, cancellable_, &err);
    if (err || !addr) {
        if (err) g_error_free(err);
        g_clear_object(&cancellable_);
        return;
    }
    // Use a dedicated connection because BecomeMonitor turns the connection into
    // a passive monitor that cannot issue normal method calls afterwards.
    auto* ctx = new MonitorCtx{this, alive_};
    g_dbus_connection_new_for_address(
        addr,
        static_cast<GDBusConnectionFlags>(
            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
        nullptr,
        cancellable_,
        &NotifDbus::OnMonitorConnectDone,
        ctx);
    g_free(addr);
}

void NotifDbus::StopMonitor() {
    if (cancellable_) {
        g_cancellable_cancel(cancellable_);
        g_clear_object(&cancellable_);
    }
    if (monConn_) {
        if (filterId_) {
            g_dbus_connection_remove_filter(monConn_, filterId_);
            filterId_ = 0;
        }
        g_clear_object(&monConn_);
    }
}

void NotifDbus::OnMonitorConnectDone(GObject* /*source*/, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<MonitorCtx> ctx(static_cast<MonitorCtx*>(userData));
    GError* err = nullptr;
    GDBusConnection* conn = g_dbus_connection_new_for_address_finish(res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_ || !ctx->self->listenEnabled_) {
        g_object_unref(conn);
        return;
    }
    NotifDbus* self = ctx->self;
    self->monConn_ = conn;
    self->filterId_ = g_dbus_connection_add_filter(
        self->monConn_,
        &NotifDbus::OnMonitorFilter,
        new MonitorCtx{self, self->alive_},
        +[](gpointer data) { delete static_cast<MonitorCtx*>(data); });

    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&b, "s",
                          "interface='org.freedesktop.Notifications',member='Notify',type='method_call'");
    g_dbus_connection_call(
        self->monConn_,
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus.Monitoring",
        "BecomeMonitor",
        g_variant_new("(asu)", &b, 0u),
        nullptr,
        G_DBUS_CALL_FLAGS_NONE,
        2000,
        self->cancellable_,
        &NotifDbus::OnBecomeMonitorDone,
        new MonitorCtx{self, self->alive_});
}

void NotifDbus::OnBecomeMonitorDone(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<MonitorCtx> ctx(static_cast<MonitorCtx*>(userData));
    GError* err = nullptr;
    GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (ret) g_variant_unref(ret);
    if (err) {
        // Bus policy may disallow BecomeMonitor; fall back cleanly to local notifications only.
        g_error_free(err);
        if (ctx->alive && ctx->alive->load()) {
            ctx->self->StopMonitor();
        }
    }
}

GDBusMessage* NotifDbus::OnMonitorFilter(GDBusConnection* /*conn*/,
                                         GDBusMessage* message,
                                         gboolean incoming,
                                         gpointer userData) {
    auto* ctx = static_cast<MonitorCtx*>(userData);
    if (!ctx || !ctx->alive || !ctx->alive->load()) return message;
    if (!incoming) return message;
    if (g_dbus_message_get_message_type(message) != G_DBUS_MESSAGE_TYPE_METHOD_CALL) {
        return message;
    }
    const gchar* iface = g_dbus_message_get_interface(message);
    const gchar* member = g_dbus_message_get_member(message);
    if (!iface || !member ||
        std::strcmp(iface, "org.freedesktop.Notifications") != 0 ||
        std::strcmp(member, "Notify") != 0) {
        return message;
    }

    GVariant* body = g_dbus_message_get_body(message);
    if (!body || !g_variant_is_of_type(body, G_VARIANT_TYPE("(susssasa{sv}i)"))) {
        return message;
    }

    const gchar* appName = nullptr;
    guint32 replacesId = 0;
    const gchar* appIcon = nullptr;
    const gchar* summary = nullptr;
    const gchar* text = nullptr;
    GVariant* actions = nullptr;
    GVariant* hints = nullptr;
    gint32 timeout = -1;
    g_variant_get(body, "(&su&s&s&s@as@a{sv}i)",
                  &appName, &replacesId, &appIcon, &summary, &text, &actions, &hints, &timeout);

    int urgency = 1;
    if (hints) {
        GVariant* urgVar = g_variant_lookup_value(hints, "urgency", G_VARIANT_TYPE_BYTE);
        if (urgVar) {
            urgency = static_cast<int>(g_variant_get_byte(urgVar));
            g_variant_unref(urgVar);
        }
        g_variant_unref(hints);
    }
    if (actions) g_variant_unref(actions);

    if (appName && std::strcmp(appName, "mydock") == 0) {
        return message;
    }

    auto* inc = new IncomingNotif();
    inc->self = ctx->self;
    inc->alive = ctx->alive;
    inc->replacesId = replacesId;
    inc->appName = appName ? appName : "";
    inc->appIcon = appIcon ? appIcon : "";
    inc->summary = summary ? StripMarkupLite(summary) : "";
    inc->body = text ? StripMarkupLite(text) : "";
    inc->urgency = urgency;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, &NotifDbus::DispatchIncomingIdle, inc, nullptr);
    return message;
}

gboolean NotifDbus::DispatchIncomingIdle(gpointer userData) {
    auto* inc = static_cast<IncomingNotif*>(userData);
    if (inc->alive && inc->alive->load() && inc->self && inc->self->started_) {
        inc->self->IngestNotification(inc->appName, inc->appIcon, inc->summary, inc->body, inc->urgency, inc->replacesId);
    }
    delete inc;
    return G_SOURCE_REMOVE;
}

void NotifDbus::IngestNotification(const std::string& appName,
                                   const std::string& appIcon,
                                   const std::string& summary,
                                   const std::string& body,
                                   int urgency,
                                   uint32_t replacesId) {
    NotifItem item;
    item.id = nextId_++;
    item.sourceReplacesId = replacesId;
    item.appName = appName.empty() ? "App" : appName;
    item.appIcon = appIcon;
    item.summary = summary;
    item.body = body;
    item.epochSec = static_cast<int64_t>(std::time(nullptr));
    item.receivedMonoUs = g_get_monotonic_time();
    item.urgency = urgency;

    const std::string key = ToLowerAscii(item.appName);
    if (auto it = rules_.find(key); it != rules_.end()) {
        if (it->second.untilEpoch == 0 || it->second.untilEpoch > item.epochSec) {
            item.muted = it->second.mute;
            item.bellOnly = it->second.bellOnly;
        }
    }

    if (item.muted) {
        return;
    }

    if (replacesId > 0) {
        auto existing = std::find_if(items_.begin(), items_.end(), [&](const NotifItem& n) {
            return n.sourceReplacesId == replacesId && ToLowerAscii(n.appName) == key;
        });
        if (existing != items_.end()) {
            items_.erase(existing);
        }
    }

    items_.insert(items_.begin(), item);
    if (items_.size() > kMaxNotifs) {
        items_.resize(kMaxNotifs);
    }
    if (onNotif_) onNotif_(items_.front());
    if (onChanged_) onChanged_();
}

void NotifDbus::PushLocal(const std::string& appName,
                          const std::string& summary,
                          const std::string& body,
                          int urgency) {
    IngestNotification(appName, "mydock", summary, body, urgency);
}

bool NotifDbus::SendDesktopNotification(const std::string& summary,
                                        const std::string& body,
                                        const std::string& icon) {
    GError* err = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (err || !bus) {
        if (err) g_error_free(err);
        return false;
    }
    GVariantBuilder actions;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    GVariantBuilder hints;
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));

    g_dbus_connection_call(
        bus,
        "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications",
        "Notify",
        g_variant_new("(susssasa{sv}i)",
                      "mydock",
                      0u,
                      icon.c_str(),
                      summary.c_str(),
                      body.c_str(),
                      &actions,
                      &hints,
                      5000),
        nullptr,
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        nullptr,
        nullptr,
        nullptr);
    g_object_unref(bus);
    return true;
}

void NotifDbus::SetDnd(bool on, int minutes) {
    dnd_ = on;
    if (on && minutes > 0) {
        dndUntilMonoUs_ = g_get_monotonic_time() + static_cast<int64_t>(minutes) * 60LL * 1000000LL;
    } else {
        dndUntilMonoUs_ = 0;
    }
    if (onChanged_) {
        onChanged_();
    }
}

bool NotifDbus::IsDnd() const {
    if (!dnd_) return false;
    if (dndUntilMonoUs_ > 0 && g_get_monotonic_time() >= dndUntilMonoUs_) {
        return false;
    }
    return true;
}

int64_t NotifDbus::DndRemainingSec() const {
    if (!IsDnd() || dndUntilMonoUs_ == 0) return 0;
    const int64_t remUs = dndUntilMonoUs_ - g_get_monotonic_time();
    return remUs > 0 ? remUs / 1000000LL : 0;
}

const NotifItem* NotifDbus::ActiveBanner(int64_t nowMonoUs) const {
    if (IsDnd()) return nullptr;
    for (const auto& it : items_) {
        if (it.bellOnly || it.muted) continue;
        if (it.id == bannerDismissedId_) continue;
        if (nowMonoUs - it.receivedMonoUs < kBannerDurationUs) {
            return &it;
        }
        break;
    }
    return nullptr;
}

void NotifDbus::DismissBanner() {
    if (const NotifItem* active = ActiveBanner(g_get_monotonic_time())) {
        bannerDismissedId_ = active->id;
    } else if (!items_.empty()) {
        bannerDismissedId_ = items_.front().id;
    }
    if (onChanged_) onChanged_();
}

void NotifDbus::MarkAllRead() {
    bool changed = false;
    for (auto& it : items_) {
        if (!it.read) {
            it.read = true;
            changed = true;
        }
    }
    if (changed && onChanged_) onChanged_();
}

int NotifDbus::UnreadCount() const {
    int count = 0;
    for (const auto& it : items_) {
        if (!it.read) ++count;
    }
    return count;
}

void NotifDbus::Remove(uint32_t id) {
    auto it = std::remove_if(items_.begin(), items_.end(), [id](const NotifItem& n) { return n.id == id; });
    if (it != items_.end()) {
        items_.erase(it, items_.end());
        if (onChanged_) onChanged_();
    }
}

void NotifDbus::Clear() {
    if (!items_.empty()) {
        items_.clear();
        bannerDismissedId_ = 0;
        if (onChanged_) onChanged_();
    }
}

}  // namespace mydock::linux_app
