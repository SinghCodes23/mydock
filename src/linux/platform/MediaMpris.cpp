#include "platform/MediaMpris.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace mydock::linux_app {

namespace {

constexpr const char* kMprisPrefix = "org.mpris.MediaPlayer2.";
constexpr const char* kMprisPath = "/org/mpris/MediaPlayer2";
constexpr const char* kMprisPlayerIface = "org.mpris.MediaPlayer2.Player";
constexpr const char* kMprisRootIface = "org.mpris.MediaPlayer2";

std::string PrettyPlayerName(const std::string& busName) {
    std::string s = busName;
    if (s.rfind(kMprisPrefix, 0) == 0) {
        s.erase(0, std::strlen(kMprisPrefix));
    }
    const size_t dot = s.find('.');
    if (dot != std::string::npos) {
        s.resize(dot);
    }
    if (!s.empty()) {
        s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    }
    return s;
}

std::string FileUriToPath(const std::string& uri) {
    if (uri.rfind("file://", 0) != 0) return {};
    gchar* path = g_filename_from_uri(uri.c_str(), nullptr, nullptr);
    if (!path) return {};
    std::string out(path);
    g_free(path);
    return out;
}

struct AliveCtx {
    MediaMpris* self = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
};

struct PlayerQueryCtx {
    MediaMpris* self = nullptr;
    std::shared_ptr<std::atomic<bool>> alive;
    std::string busName;
};

void DestroyAliveCtx(gpointer data) {
    delete static_cast<AliveCtx*>(data);
}

}  // namespace

int64_t MediaState::InterpolatedPositionMs(int64_t nowMonoUs) const {
    if (!playing || lastPosUpdateUs <= 0 || nowMonoUs <= lastPosUpdateUs) {
        return positionMs;
    }
    const int64_t deltaMs = (nowMonoUs - lastPosUpdateUs) / 1000;
    int64_t pos = positionMs + deltaMs;
    if (durationMs > 0) {
        pos = std::min(pos, durationMs);
    }
    return std::max<int64_t>(0, pos);
}

MediaMpris::~MediaMpris() {
    Stop();
}

void MediaMpris::Start(ChangeCallback cb) {
    if (started_) return;
    started_ = true;
    alive_ = std::make_shared<std::atomic<bool>>(true);
    onChange_ = std::move(cb);
    cancellable_ = g_cancellable_new();
    auto* ctx = new AliveCtx{this, alive_};
    g_bus_get(G_BUS_TYPE_SESSION, cancellable_, &MediaMpris::OnBusReady, ctx);
}

void MediaMpris::Stop() {
    if (!started_) return;
    started_ = false;
    if (alive_) alive_->store(false);
    onChange_ = nullptr;

    if (cancellable_) {
        g_cancellable_cancel(cancellable_);
        g_clear_object(&cancellable_);
    }
    if (bus_) {
        if (subNameOwner_) g_dbus_connection_signal_unsubscribe(bus_, subNameOwner_);
        if (subProps_) g_dbus_connection_signal_unsubscribe(bus_, subProps_);
        if (subSeeked_) g_dbus_connection_signal_unsubscribe(bus_, subSeeked_);
        subNameOwner_ = 0;
        subProps_ = 0;
        subSeeked_ = 0;
        g_clear_object(&bus_);
    }
    ownerToBus_.clear();
    busToOwner_.clear();
    identities_.clear();
    preferredBus_.clear();
    players_.clear();
}

std::string MediaMpris::LabelForPlayer(const std::string& busName) const {
    if (auto it = identities_.find(busName); it != identities_.end() && !it->second.empty()) {
        return it->second;
    }
    return PrettyPlayerName(busName);
}

std::vector<MediaSource> MediaMpris::Sources() const {
    std::vector<MediaSource> out;
    out.reserve(players_.size());
    for (const auto& p : players_) {
        out.push_back(MediaSource{p, LabelForPlayer(p)});
    }
    return out;
}

void MediaMpris::SelectPlayer(const std::string& busName) {
    if (busName.empty()) return;
    if (std::find(players_.begin(), players_.end(), busName) == players_.end()) {
        return;
    }
    preferredBus_ = busName;
    FetchPlayerProps(busName);
    if (identities_.find(busName) == identities_.end()) {
        FetchPlayerIdentity(busName);
    }
}

void MediaMpris::NextPlayer() {
    if (players_.size() < 2) return;
    auto it = std::find(players_.begin(), players_.end(), state_.busName);
    size_t nextIdx = 0;
    if (it != players_.end()) {
        nextIdx = (static_cast<size_t>(it - players_.begin()) + 1) % players_.size();
    }
    SelectPlayer(players_[nextIdx]);
}

void MediaMpris::OnBusReady(GObject* /*source*/, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<AliveCtx> ctx(static_cast<AliveCtx*>(userData));
    GError* err = nullptr;
    GDBusConnection* conn = g_bus_get_finish(res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_) {
        g_object_unref(conn);
        return;
    }
    MediaMpris* self = ctx->self;
    self->bus_ = conn;

    self->subNameOwner_ = g_dbus_connection_signal_subscribe(
        self->bus_,
        "org.freedesktop.DBus",
        "org.freedesktop.DBus",
        "NameOwnerChanged",
        "/org/freedesktop/DBus",
        nullptr,
        G_DBUS_SIGNAL_FLAGS_NONE,
        &MediaMpris::OnNameOwnerChanged,
        new AliveCtx{self, self->alive_},
        &DestroyAliveCtx);

    self->subProps_ = g_dbus_connection_signal_subscribe(
        self->bus_,
        nullptr,
        "org.freedesktop.DBus.Properties",
        "PropertiesChanged",
        kMprisPath,
        kMprisPlayerIface,
        G_DBUS_SIGNAL_FLAGS_NONE,
        &MediaMpris::OnPropertiesChanged,
        new AliveCtx{self, self->alive_},
        &DestroyAliveCtx);

    self->subSeeked_ = g_dbus_connection_signal_subscribe(
        self->bus_,
        nullptr,
        kMprisPlayerIface,
        "Seeked",
        kMprisPath,
        nullptr,
        G_DBUS_SIGNAL_FLAGS_NONE,
        &MediaMpris::OnSeeked,
        new AliveCtx{self, self->alive_},
        &DestroyAliveCtx);

    self->Refresh();
}

void MediaMpris::Refresh() {
    if (!bus_ || !started_) return;
    auto* ctx = new AliveCtx{this, alive_};
    g_dbus_connection_call(
        bus_,
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "ListNames",
        nullptr,
        G_VARIANT_TYPE("(as)"),
        G_DBUS_CALL_FLAGS_NONE,
        2000,
        cancellable_,
        &MediaMpris::OnListNamesDone,
        ctx);
}

void MediaMpris::OnListNamesDone(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<AliveCtx> ctx(static_cast<AliveCtx*>(userData));
    GError* err = nullptr;
    GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_) {
        g_variant_unref(ret);
        return;
    }
    MediaMpris* self = ctx->self;

    self->players_.clear();
    GVariantIter* iter = nullptr;
    g_variant_get(ret, "(as)", &iter);
    const gchar* name = nullptr;
    while (g_variant_iter_next(iter, "&s", &name)) {
        if (name && std::strncmp(name, kMprisPrefix, std::strlen(kMprisPrefix)) == 0) {
            self->players_.emplace_back(name);
        }
    }
    g_variant_iter_free(iter);
    g_variant_unref(ret);

    // Prune stale owner & identity mappings for players that vanished.
    for (auto it = self->busToOwner_.begin(); it != self->busToOwner_.end();) {
        if (std::find(self->players_.begin(), self->players_.end(), it->first) == self->players_.end()) {
            self->ownerToBus_.erase(it->second);
            it = self->busToOwner_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = self->identities_.begin(); it != self->identities_.end();) {
        if (std::find(self->players_.begin(), self->players_.end(), it->first) == self->players_.end()) {
            it = self->identities_.erase(it);
        } else {
            ++it;
        }
    }
    if (!self->preferredBus_.empty() &&
        std::find(self->players_.begin(), self->players_.end(), self->preferredBus_) == self->players_.end()) {
        self->preferredBus_.clear();
    }

    if (self->players_.empty()) {
        self->state_ = MediaState{};
        self->trackId_.clear();
        self->EmitChange();
        return;
    }

    if (!self->state_.busName.empty() &&
        std::find(self->players_.begin(), self->players_.end(), self->state_.busName) == self->players_.end()) {
        self->state_ = MediaState{};
        self->trackId_.clear();
    }

    // Keep current player if still present, and also probe others to prefer a playing player.
    for (const auto& p : self->players_) {
        self->FetchNameOwner(p);
        self->FetchPlayerProps(p);
    }
}

void MediaMpris::FetchNameOwner(const std::string& busName) {
    if (!bus_ || !started_) return;
    auto* ctx = new PlayerQueryCtx{this, alive_, busName};
    g_dbus_connection_call(
        bus_,
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "GetNameOwner",
        g_variant_new("(s)", busName.c_str()),
        G_VARIANT_TYPE("(s)"),
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        cancellable_,
        &MediaMpris::OnGetNameOwnerDone,
        ctx);
}

void MediaMpris::OnGetNameOwnerDone(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<PlayerQueryCtx> ctx(static_cast<PlayerQueryCtx*>(userData));
    GError* err = nullptr;
    GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_) {
        g_variant_unref(ret);
        return;
    }
    MediaMpris* self = ctx->self;
    const gchar* owner = nullptr;
    g_variant_get(ret, "(&s)", &owner);
    if (owner && owner[0] != '\0') {
        if (auto oldIt = self->busToOwner_.find(ctx->busName); oldIt != self->busToOwner_.end()) {
            self->ownerToBus_.erase(oldIt->second);
        }
        self->busToOwner_[ctx->busName] = owner;
        self->ownerToBus_[owner] = ctx->busName;
    }
    g_variant_unref(ret);
}

std::string MediaMpris::ResolveBusName(const char* sender) const {
    if (!sender || sender[0] == '\0') return {};
    if (std::strncmp(sender, kMprisPrefix, std::strlen(kMprisPrefix)) == 0) {
        return std::string(sender);
    }
    if (auto it = ownerToBus_.find(sender); it != ownerToBus_.end()) {
        return it->second;
    }
    return {};
}

void MediaMpris::FetchPlayerProps(const std::string& busName) {
    if (!bus_ || !started_) return;
    auto* ctx = new PlayerQueryCtx{this, alive_, busName};
    g_dbus_connection_call(
        bus_,
        busName.c_str(),
        kMprisPath,
        "org.freedesktop.DBus.Properties",
        "GetAll",
        g_variant_new("(s)", kMprisPlayerIface),
        G_VARIANT_TYPE("(a{sv})"),
        G_DBUS_CALL_FLAGS_NONE,
        2000,
        cancellable_,
        &MediaMpris::OnGetAllDone,
        ctx);
}

void MediaMpris::OnGetAllDone(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<PlayerQueryCtx> ctx(static_cast<PlayerQueryCtx*>(userData));
    GError* err = nullptr;
    GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_) {
        g_variant_unref(ret);
        return;
    }
    MediaMpris* self = ctx->self;
    const std::string busName = std::move(ctx->busName);

    GVariant* dict = g_variant_get_child_value(ret, 0);

    bool isPlaying = false;
    GVariant* statusVar = g_variant_lookup_value(dict, "PlaybackStatus", G_VARIANT_TYPE_STRING);
    if (statusVar) {
        const gchar* st = g_variant_get_string(statusVar, nullptr);
        isPlaying = (st && std::strcmp(st, "Playing") == 0);
        g_variant_unref(statusVar);
    }

    const bool hasPreferred = !self->preferredBus_.empty();
    const bool switchPlayer =
        !self->state_.active ||
        self->state_.busName == busName ||
        (hasPreferred && busName == self->preferredBus_) ||
        (!hasPreferred && isPlaying && !self->state_.playing);

    if (switchPlayer) {
        const bool isNewPlayer = (self->state_.busName != busName);
        if (isNewPlayer) {
            self->state_ = MediaState{};
            self->state_.busName = busName;
            self->state_.playerName = self->LabelForPlayer(busName);
            self->trackId_.clear();
        }
        self->state_.active = true;
        self->ApplyPropertiesDict(dict, true);

        if (isNewPlayer || self->identities_.find(busName) == self->identities_.end()) {
            self->FetchPlayerIdentity(busName);
        }
        self->EmitChange();
    } else if (self->identities_.find(busName) == self->identities_.end()) {
        self->FetchPlayerIdentity(busName);
    }

    g_variant_unref(dict);
    g_variant_unref(ret);
}

void MediaMpris::FetchPlayerIdentity(const std::string& busName) {
    if (!bus_ || !started_ || busName.empty()) return;
    auto* idCtx = new PlayerQueryCtx{this, alive_, busName};
    g_dbus_connection_call(
        bus_,
        busName.c_str(),
        kMprisPath,
        "org.freedesktop.DBus.Properties",
        "Get",
        g_variant_new("(ss)", kMprisRootIface, "Identity"),
        G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        cancellable_,
        &MediaMpris::OnGetIdentityDone,
        idCtx);
}

void MediaMpris::OnGetIdentityDone(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<PlayerQueryCtx> ctx(static_cast<PlayerQueryCtx*>(userData));
    GError* err = nullptr;
    GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_) {
        g_variant_unref(ret);
        return;
    }
    MediaMpris* self = ctx->self;
    GVariant* val = nullptr;
    g_variant_get(ret, "(v)", &val);
    if (val && g_variant_is_of_type(val, G_VARIANT_TYPE_STRING)) {
        const gchar* id = g_variant_get_string(val, nullptr);
        if (id && id[0] != '\0') {
            self->identities_[ctx->busName] = id;
            if (self->state_.busName == ctx->busName) {
                self->state_.playerName = id;
                self->EmitChange();
            } else if (self->players_.size() > 1) {
                self->EmitChange();
            }
        }
    }
    if (val) g_variant_unref(val);
    g_variant_unref(ret);
}

void MediaMpris::ApplyMetadata(GVariant* metaDict) {
    if (!metaDict) return;

    auto readStr = [&](const char* key) -> std::string {
        GVariant* v = g_variant_lookup_value(metaDict, key, G_VARIANT_TYPE_STRING);
        if (!v) return {};
        std::string out(g_variant_get_string(v, nullptr));
        g_variant_unref(v);
        return out;
    };

    const std::string newTitle = readStr("xesam:title");
    const std::string newAlbum = readStr("xesam:album");
    const std::string newArtUrl = readStr("mpris:artUrl");

    std::string newArtist;
    GVariant* artistArr = g_variant_lookup_value(metaDict, "xesam:artist", G_VARIANT_TYPE_STRING_ARRAY);
    if (artistArr) {
        gsize len = 0;
        const gchar** items = g_variant_get_strv(artistArr, &len);
        for (gsize i = 0; i < len; ++i) {
            if (!items[i] || items[i][0] == '\0') continue;
            if (!newArtist.empty()) newArtist += ", ";
            newArtist += items[i];
        }
        g_free(items);
        g_variant_unref(artistArr);
    }

    int64_t newDurationMs = 0;
    GVariant* lenVar = g_variant_lookup_value(metaDict, "mpris:length", nullptr);
    if (lenVar) {
        if (g_variant_is_of_type(lenVar, G_VARIANT_TYPE_INT64)) {
            newDurationMs = std::max<int64_t>(0, g_variant_get_int64(lenVar) / 1000);
        } else if (g_variant_is_of_type(lenVar, G_VARIANT_TYPE_UINT64)) {
            newDurationMs = static_cast<int64_t>(g_variant_get_uint64(lenVar) / 1000);
        }
        g_variant_unref(lenVar);
    }

    std::string newTrackId;
    GVariant* tidVar = g_variant_lookup_value(metaDict, "mpris:trackid", nullptr);
    if (tidVar) {
        if (g_variant_is_of_type(tidVar, G_VARIANT_TYPE_OBJECT_PATH) ||
            g_variant_is_of_type(tidVar, G_VARIANT_TYPE_STRING)) {
            newTrackId = g_variant_get_string(tidVar, nullptr);
        }
        g_variant_unref(tidVar);
    }

    if (newTrackId != trackId_ || newTitle != state_.title) {
        trackId_ = newTrackId;
        state_.positionMs = 0;
        state_.lastPosUpdateUs = g_get_monotonic_time();
    }

    state_.title = newTitle;
    state_.artist = newArtist;
    state_.album = newAlbum;
    state_.durationMs = newDurationMs;
    if (newArtUrl != state_.artUrl) {
        state_.artUrl = newArtUrl;
        state_.artPath = FileUriToPath(newArtUrl);
    }
}

void MediaMpris::ApplyPropertiesDict(GVariant* dict, bool isFullSnapshot) {
    GVariantIter iter;
    const gchar* key = nullptr;
    GVariant* val = nullptr;
    g_variant_iter_init(&iter, dict);
    const int64_t nowUs = g_get_monotonic_time();

    while (g_variant_iter_next(&iter, "{&sv}", &key, &val)) {
        if (std::strcmp(key, "PlaybackStatus") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_STRING)) {
            const gchar* st = g_variant_get_string(val, nullptr);
            const bool nowPlaying = (st && std::strcmp(st, "Playing") == 0);
            if (nowPlaying != state_.playing || isFullSnapshot) {
                state_.positionMs = state_.InterpolatedPositionMs(nowUs);
                state_.lastPosUpdateUs = nowUs;
                state_.playing = nowPlaying;
                state_.lastActivityUs = nowUs;
            }
        } else if (std::strcmp(key, "Metadata") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE("a{sv}"))) {
            ApplyMetadata(val);
            state_.lastActivityUs = nowUs;
        } else if (std::strcmp(key, "Position") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_INT64)) {
            state_.positionMs = std::max<int64_t>(0, g_variant_get_int64(val) / 1000);
            state_.lastPosUpdateUs = nowUs;
        } else if (std::strcmp(key, "Volume") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_DOUBLE)) {
            state_.volume = std::clamp(g_variant_get_double(val), 0.0, 1.0);
        } else if (std::strcmp(key, "Shuffle") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.shuffle = g_variant_get_boolean(val) != FALSE;
        } else if (std::strcmp(key, "LoopStatus") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_STRING)) {
            state_.loopStatus = g_variant_get_string(val, nullptr);
        } else if (std::strcmp(key, "CanPlay") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.canPlay = g_variant_get_boolean(val) != FALSE;
        } else if (std::strcmp(key, "CanPause") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.canPause = g_variant_get_boolean(val) != FALSE;
        } else if (std::strcmp(key, "CanGoNext") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.canGoNext = g_variant_get_boolean(val) != FALSE;
        } else if (std::strcmp(key, "CanGoPrevious") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.canGoPrevious = g_variant_get_boolean(val) != FALSE;
        } else if (std::strcmp(key, "CanSeek") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.canSeek = g_variant_get_boolean(val) != FALSE;
        } else if (std::strcmp(key, "CanControl") == 0 && g_variant_is_of_type(val, G_VARIANT_TYPE_BOOLEAN)) {
            state_.canControl = g_variant_get_boolean(val) != FALSE;
        }
        g_variant_unref(val);
    }
    if (state_.lastActivityUs == 0) {
        state_.lastActivityUs = nowUs;
    }
}

void MediaMpris::OnNameOwnerChanged(GDBusConnection* /*conn*/,
                                    const gchar* /*sender*/,
                                    const gchar* /*objectPath*/,
                                    const gchar* /*ifaceName*/,
                                    const gchar* /*signalName*/,
                                    GVariant* parameters,
                                    gpointer userData) {
    auto* ctx = static_cast<AliveCtx*>(userData);
    if (!ctx || !ctx->alive || !ctx->alive->load() || !ctx->self->started_) return;
    MediaMpris* self = ctx->self;
    const gchar* name = nullptr;
    const gchar* oldOwner = nullptr;
    const gchar* newOwner = nullptr;
    g_variant_get(parameters, "(&s&s&s)", &name, &oldOwner, &newOwner);
    if (!name || std::strncmp(name, kMprisPrefix, std::strlen(kMprisPrefix)) != 0) {
        return;
    }
    if (oldOwner && oldOwner[0] != '\0') {
        self->ownerToBus_.erase(oldOwner);
    }
    if (newOwner && newOwner[0] != '\0') {
        if (auto oldIt = self->busToOwner_.find(name); oldIt != self->busToOwner_.end()) {
            self->ownerToBus_.erase(oldIt->second);
        }
        self->busToOwner_[name] = newOwner;
        self->ownerToBus_[newOwner] = name;
    } else {
        self->busToOwner_.erase(name);
    }
    self->Refresh();
}

void MediaMpris::OnPropertiesChanged(GDBusConnection* /*conn*/,
                                     const gchar* sender,
                                     const gchar* /*objectPath*/,
                                     const gchar* /*ifaceName*/,
                                     const gchar* /*signalName*/,
                                     GVariant* parameters,
                                     gpointer userData) {
    auto* ctx = static_cast<AliveCtx*>(userData);
    if (!ctx || !ctx->alive || !ctx->alive->load() || !ctx->self->started_) return;
    MediaMpris* self = ctx->self;

    const gchar* iface = nullptr;
    GVariant* changed = nullptr;
    GVariant* invalidated = nullptr;
    g_variant_get(parameters, "(&s@a{sv}@as)", &iface, &changed, &invalidated);

    const std::string resolved = self->ResolveBusName(sender);
    const bool matchesActive = !resolved.empty() && self->state_.busName == resolved;
    if (!matchesActive) {
        GVariant* stVar = g_variant_lookup_value(changed, "PlaybackStatus", G_VARIANT_TYPE_STRING);
        if (stVar) {
            const gchar* st = g_variant_get_string(stVar, nullptr);
            if (st && std::strcmp(st, "Playing") == 0) {
                g_variant_unref(stVar);
                g_variant_unref(changed);
                g_variant_unref(invalidated);
                self->preferredBus_.clear();
                if (!resolved.empty()) {
                    self->FetchPlayerProps(resolved);
                } else {
                    self->Refresh();
                }
                return;
            }
            g_variant_unref(stVar);
        }
        g_variant_unref(changed);
        g_variant_unref(invalidated);
        if (!self->state_.active) {
            self->Refresh();
        }
        return;
    }

    self->ApplyPropertiesDict(changed, false);
    self->PollPosition();
    self->EmitChange();

    g_variant_unref(changed);
    g_variant_unref(invalidated);
}

void MediaMpris::OnSeeked(GDBusConnection* /*conn*/,
                          const gchar* sender,
                          const gchar* /*objectPath*/,
                          const gchar* /*ifaceName*/,
                          const gchar* /*signalName*/,
                          GVariant* parameters,
                          gpointer userData) {
    auto* ctx = static_cast<AliveCtx*>(userData);
    if (!ctx || !ctx->alive || !ctx->alive->load() || !ctx->self->started_) return;
    MediaMpris* self = ctx->self;
    const std::string resolved = self->ResolveBusName(sender);
    if (resolved.empty() || self->state_.busName != resolved) return;
    gint64 posUs = 0;
    g_variant_get(parameters, "(x)", &posUs);
    self->state_.positionMs = std::max<int64_t>(0, posUs / 1000);
    self->state_.lastPosUpdateUs = g_get_monotonic_time();
    self->EmitChange();
}

void MediaMpris::PollPosition() {
    if (!bus_ || !started_ || !state_.active || state_.busName.empty()) return;
    auto* ctx = new PlayerQueryCtx{this, alive_, state_.busName};
    g_dbus_connection_call(
        bus_,
        state_.busName.c_str(),
        kMprisPath,
        "org.freedesktop.DBus.Properties",
        "Get",
        g_variant_new("(ss)", kMprisPlayerIface, "Position"),
        G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        cancellable_,
        &MediaMpris::OnGetPositionDone,
        ctx);
}

void MediaMpris::OnGetPositionDone(GObject* source, GAsyncResult* res, gpointer userData) {
    std::unique_ptr<PlayerQueryCtx> ctx(static_cast<PlayerQueryCtx*>(userData));
    GError* err = nullptr;
    GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &err);
    if (err) {
        g_error_free(err);
        return;
    }
    if (!ctx->alive || !ctx->alive->load() || !ctx->self->started_) {
        g_variant_unref(ret);
        return;
    }
    MediaMpris* self = ctx->self;
    if (self->state_.busName == ctx->busName) {
        GVariant* val = nullptr;
        g_variant_get(ret, "(v)", &val);
        if (val && g_variant_is_of_type(val, G_VARIANT_TYPE_INT64)) {
            self->state_.positionMs = std::max<int64_t>(0, g_variant_get_int64(val) / 1000);
            self->state_.lastPosUpdateUs = g_get_monotonic_time();
        }
        if (val) g_variant_unref(val);
    }
    g_variant_unref(ret);
}

void MediaMpris::CallPlayerMethod(const char* method, GVariant* params) {
    if (!bus_ || !state_.active || state_.busName.empty()) return;
    g_dbus_connection_call(
        bus_,
        state_.busName.c_str(),
        kMprisPath,
        kMprisPlayerIface,
        method,
        params,
        nullptr,
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        cancellable_,
        nullptr,
        nullptr);
}

void MediaMpris::SetPlayerProperty(const char* prop, GVariant* value) {
    if (!bus_ || !state_.active || state_.busName.empty()) return;
    g_dbus_connection_call(
        bus_,
        state_.busName.c_str(),
        kMprisPath,
        "org.freedesktop.DBus.Properties",
        "Set",
        g_variant_new("(ssv)", kMprisPlayerIface, prop, value),
        nullptr,
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        cancellable_,
        nullptr,
        nullptr);
}

void MediaMpris::PlayPause() {
    CallPlayerMethod("PlayPause");
}

void MediaMpris::Next() {
    CallPlayerMethod("Next");
}

void MediaMpris::Previous() {
    CallPlayerMethod("Previous");
}

void MediaMpris::SeekToMs(int64_t posMs) {
    if (!state_.active || trackId_.empty() || !state_.canSeek ||
        !g_variant_is_object_path(trackId_.c_str())) {
        return;
    }
    const int64_t clamped = state_.durationMs > 0
                                ? std::clamp<int64_t>(posMs, 0, state_.durationMs)
                                : std::max<int64_t>(0, posMs);
    CallPlayerMethod("SetPosition", g_variant_new("(ox)", trackId_.c_str(), clamped * 1000));
    state_.positionMs = clamped;
    state_.lastPosUpdateUs = g_get_monotonic_time();
    EmitChange();
}

void MediaMpris::SetVolume(double vol) {
    const double clamped = std::clamp(vol, 0.0, 1.0);
    state_.volume = clamped;
    SetPlayerProperty("Volume", g_variant_new_double(clamped));
    EmitChange();
}

void MediaMpris::ToggleShuffle() {
    state_.shuffle = !state_.shuffle;
    SetPlayerProperty("Shuffle", g_variant_new_boolean(state_.shuffle ? TRUE : FALSE));
    EmitChange();
}

void MediaMpris::CycleLoop() {
    std::string next = "None";
    if (state_.loopStatus == "None") next = "Playlist";
    else if (state_.loopStatus == "Playlist") next = "Track";
    else next = "None";
    state_.loopStatus = next;
    SetPlayerProperty("LoopStatus", g_variant_new_string(next.c_str()));
    EmitChange();
}

void MediaMpris::Raise() {
    if (!bus_ || !state_.active || state_.busName.empty()) return;
    g_dbus_connection_call(
        bus_,
        state_.busName.c_str(),
        kMprisPath,
        kMprisRootIface,
        "Raise",
        nullptr,
        nullptr,
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        cancellable_,
        nullptr,
        nullptr);
}

void MediaMpris::EmitChange() {
    if (onChange_) {
        onChange_(state_);
    }
}

}  // namespace mydock::linux_app
