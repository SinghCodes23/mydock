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

// Brings the app to the front when it already has a window, otherwise starts it.
void ActivateApp(const std::wstring& target);

}  // namespace mydock
