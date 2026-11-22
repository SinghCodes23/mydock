#pragma once
// Synced lyrics from lrclib.net, fetched on a worker thread over WinHTTP only when the lyrics panel is opened
// for a track. The result comes back as one posted message; nothing is kept for earlier tracks.
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

inline constexpr UINT WM_LYRICS = WM_APP + 22;  // lParam = new LyricsResult* (the receiver deletes it)

struct LyricLine {
    int64_t ms = 0;
    std::wstring text;
};

enum class LyricsState { None, Loading, Ready, NotFound, Unsynced };

struct LyricsResult {
    uint64_t gen = 0;
    LyricsState state = LyricsState::NotFound;
    std::vector<LyricLine> lines;
};

void FetchLyrics(HWND owner, uint64_t gen, const std::wstring& artist, const std::wstring& title, int durSec);

// Exposed for tests: "[01:23.45] text" lines (several stamps per line allowed), sorted by time, empty lines dropped.
std::vector<LyricLine> ParseLrc(const std::string& utf8);
