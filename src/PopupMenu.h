#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace mydock {

struct PopupItem {
    UINT id = 0;
    std::wstring text;
    bool checked = false;
    bool enabled = true;
    bool sep = false;
};

// Our own right-click menu: a layered popup drawn with Direct2D (matte black, soft rounded corners, no frame, no outline).
// Modal: returns the chosen id, or 0 when dismissed (click elsewhere, Esc, focus lost). It never takes keyboard focus,
// so the app that was in front stays in front. Mouse + Up/Down/Enter/Esc.
UINT ShowPopupMenu(HWND owner, POINT screenPt, const std::vector<PopupItem>& items, float dpiScale);

}  // namespace mydock
