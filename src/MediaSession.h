#pragma once
// Now-playing from the Windows media transport controls (Spotify, browsers, anything that reports media).
// Everything WinRT lives in MediaSession.cpp on its own thread; the UI only sees plain data, and is told
// by one posted message (WM_MEDIA) when something changed. No polling.
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

inline constexpr UINT WM_MEDIA = WM_APP + 21;

struct MediaInfo {
    bool active = false;   // a media session exists and has a title
    bool playing = false;
    bool canPrev = false, canNext = false, canPlay = false;
    bool canShuffle = false, canRepeat = false, shuffle = false;
    int repeat = 0;  // 0 off, 1 repeat one track, 2 repeat the list
    std::wstring srcApp;  // the source app's id ("Spotify.exe", "chrome.exe", ...)
    std::wstring title, artist;
    int64_t posMs = 0, durMs = 0;  // posMs is already advanced to the moment of `stampMs`
    uint64_t stampMs = 0;          // GetTickCount64() when posMs was valid
    uint32_t artGen = 0;           // bumps whenever the art changes
    int artW = 0, artH = 0;
    uint32_t accent = 0;   // 0xRRGGBB dominant colour of the art for glows; 0 = none
    std::shared_ptr<const std::vector<uint8_t>> art;  // premultiplied BGRA, artW x artH
};

// One player Windows knows about (several can be open at once: Spotify and a browser tab, say).
struct MediaSource {
    std::wstring id;      // the source app's id
    std::wstring app;     // a short readable name ("Spotify", "Brave")
    std::wstring title, artist;
    bool playing = false;
    bool selected = false;  // the one the Music slide shows
};

class MediaSession {
public:
    MediaSession();
    ~MediaSession();
    void Start(HWND owner);
    void Stop();
    MediaInfo Get();  // a copy; also re-arms the change message
    void PlayPause();
    void Next();
    void Prev();
    void SeekMs(int64_t ms);
    void SetShuffle(bool on);
    void SetRepeat(int mode);
    std::vector<MediaSource> Sources();                 // every player that has something loaded
    void Select(const std::wstring& id);                // show this player ("" = follow what Windows calls current)
    void PlayPauseSource(const std::wstring& id);       // play/pause any listed player without switching to it
    std::wstring Debug() const;  // "stage / last error / refresh count" for the Show FPS readout

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
