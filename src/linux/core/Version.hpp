#pragma once

#include <string_view>

namespace mydock::linux_app {

inline constexpr const char* kVersion = "1.2.0";
inline constexpr const char* kReleasesUrl = "https://github.com/SinghCodes23/mydock/releases/latest";
inline constexpr const char* kRepoOwner = "SinghCodes23";
inline constexpr const char* kRepoName = "mydock";

// Compares semantic version tags like "v1.2.3" / "1.2" against `current`.
// Stops at prerelease/build suffixes ("-beta", "+build") matching Windows behavior.
bool IsNewerVersion(std::string_view latestTag, std::string_view current = kVersion);

}  // namespace mydock::linux_app
