#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mydock::linux_app {

struct LyricLine {
    int64_t timeMs = 0;
    std::string text;
};

std::vector<LyricLine> ParseLrc(std::string_view lrc);
int ActiveLyricIndex(const std::vector<LyricLine>& lines, int64_t posMs);
std::string CleanTrackTitle(std::string_view title);
bool PickBestLrclibResult(std::string_view json, int durationSec, std::string& outLyrics, bool& outSynced);
std::string UrlEncode(std::string_view s);
std::string BuildLrclibGetUrl(std::string_view artist, std::string_view track, int durationSec);
std::string BuildLrclibSearchUrl(std::string_view query);

}  // namespace mydock::linux_app
