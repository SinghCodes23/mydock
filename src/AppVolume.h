#pragma once
// Volume of the app that is playing, through Core Audio sessions. Used only on a click or drag
// (no listener, no polling). The app is matched by exe name from the media session's app id.
#include <memory>
#include <string>

bool AppVolumeGet(const std::wstring& appId, float& out);   // 0..1; false if that app has no audio session
bool AppVolumeSet(const std::wstring& appId, float value);  // sets every session of the app

// Live output level (peak, 0..1) of the playing app, for the idle pill's bars. Read a few times a second
// only while that pill is visible; Open() again if the app's audio session was recreated.
class AppMeter {
public:
    AppMeter();
    ~AppMeter();
    bool Open(const std::wstring& appId);
    void Close();
    bool Ok() const;
    float Peak() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
