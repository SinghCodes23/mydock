#pragma once
// GIO GDBus MPRIS2 client tracking active media players, metadata, album art,
// playback status, position, shuffle, loop, volume, and transport controls.

#include <gio/gio.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mydock::linux_app {

struct MediaState {
    bool active = false;
    bool playing = false;
    bool canPlay = true;
    bool canPause = true;
    bool canGoNext = true;
    bool canGoPrevious = true;
    bool canSeek = false;
    bool canControl = true;

    std::string busName;
    std::string playerName;
    std::string title;
    std::string artist;
    std::string album;
    std::string artUrl;
    std::string artPath;  // local filesystem path if artUrl is file://

    int64_t durationMs = 0;
    int64_t positionMs = 0;
    int64_t lastPosUpdateUs = 0;
    int64_t lastActivityUs = 0;

    double volume = 1.0;  // 0.0..1.0
    bool shuffle = false;
    std::string loopStatus = "None";  // "None" | "Track" | "Playlist"

    int64_t InterpolatedPositionMs(int64_t nowMonoUs) const;
};

class MediaMpris {
public:
    using ChangeCallback = std::function<void(const MediaState&)>;

    MediaMpris() = default;
    ~MediaMpris();

    MediaMpris(const MediaMpris&) = delete;
    MediaMpris& operator=(const MediaMpris&) = delete;

    void Start(ChangeCallback cb);
    void Stop();

    const MediaState& State() const { return state_; }

    void Refresh();
    void PollPosition();

    void PlayPause();
    void Next();
    void Previous();
    void SeekToMs(int64_t posMs);
    void SetVolume(double vol);
    void ToggleShuffle();
    void CycleLoop();
    void Raise();

private:
    static void OnBusReady(GObject* source, GAsyncResult* res, gpointer userData);
    static void OnListNamesDone(GObject* source, GAsyncResult* res, gpointer userData);
    static void OnGetAllDone(GObject* source, GAsyncResult* res, gpointer userData);
    static void OnGetPositionDone(GObject* source, GAsyncResult* res, gpointer userData);
    static void OnGetIdentityDone(GObject* source, GAsyncResult* res, gpointer userData);
    static void OnNameOwnerChanged(GDBusConnection* conn,
                                   const gchar* sender,
                                   const gchar* objectPath,
                                   const gchar* ifaceName,
                                   const gchar* signalName,
                                   GVariant* parameters,
                                   gpointer userData);
    static void OnPropertiesChanged(GDBusConnection* conn,
                                    const gchar* sender,
                                    const gchar* objectPath,
                                    const gchar* ifaceName,
                                    const gchar* signalName,
                                    GVariant* parameters,
                                    gpointer userData);
    static void OnSeeked(GDBusConnection* conn,
                         const gchar* sender,
                         const gchar* objectPath,
                         const gchar* ifaceName,
                         const gchar* signalName,
                         GVariant* parameters,
                         gpointer userData);

    void FetchPlayerProps(const std::string& busName);
    void ApplyPropertiesDict(GVariant* dict, bool isFullSnapshot);
    void ApplyMetadata(GVariant* metaDict);
    void CallPlayerMethod(const char* method, GVariant* params = nullptr);
    void SetPlayerProperty(const char* prop, GVariant* value);
    void EmitChange();

    GDBusConnection* bus_ = nullptr;
    GCancellable* cancellable_ = nullptr;
    guint subNameOwner_ = 0;
    guint subProps_ = 0;
    guint subSeeked_ = 0;

    std::vector<std::string> players_;
    std::string trackId_;
    MediaState state_;
    ChangeCallback onChange_;
    bool started_ = false;
};

}  // namespace mydock::linux_app
