#pragma once
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace mydock {

// A notification's source app is a "target": either an .exe path or a "shell:AppsFolder\<AUMID>" URI
// (what the Windows notification listener gives us for Store apps in Phase 4).

// Loads the app's icon as px*px premultiplied BGRA. Returns false when no icon could be read.
bool LoadAppIcon(const std::wstring& target, int px, std::vector<uint32_t>& out);
bool LoadThumb(const std::wstring& path, int px, std::vector<uint32_t>& out);  // preview picture of a file (icon if none)
std::wstring ResolveShortcut(const std::wstring& path);                         // .lnk -> real file

// Brings the app to the front when it already has a window, otherwise starts it.
// Runs an app: if it already has a window on the current virtual desktop that window comes to the front,
// otherwise (or with newWindow) it is started.
void ActivateApp(const std::wstring& target, bool newWindow = false);

}  // namespace mydock
