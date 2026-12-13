#pragma once
#include <windows.h>

#include <string>

namespace mydock {

// Asks GitHub once for the newest release of mydock (a plain public request: nothing about you is sent, nothing is stored).
// Posts `msg` to `hwnd`: wparam 1 = answered, 0 = could not reach GitHub; lparam = new std::wstring* "tag" (e.g. "v1.1.0").
void UpdateCheckAsync(HWND hwnd, UINT msg);

// true when `latestTag` ("v1.2.0") is newer than the running version.
bool IsNewerVersion(const std::wstring& latestTag);

}  // namespace mydock
