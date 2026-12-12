#pragma once
// Wi-Fi and Bluetooth on/off through Windows' radio API. Runs on a short worker thread (never blocks the UI) and posts
// the result to the window.
#include <windows.h>

namespace mydock {

enum RadioAction { kRadioQuery = 0, kRadioToggleWifi = 1, kRadioToggleBt = 2, kRadioToggleAll = 3, kRadioToggleHotspot = 4 };  // 3: airplane mode (every radio off / back on)

// Posts `msg` to `hwnd` once per radio looked at: wParam = kind (0 Wi-Fi, 1 Bluetooth) | 0x10 when it was just switched,
// lParam = 1 on, 0 off, -1 this PC has no such radio, -2 Windows did not allow it, -3 it failed.
// kind 3 = mobile hotspot (1 on, 0 off, -1 not possible here, -3 failed).
// kind 2 = "all radios off" (airplane mode): 1 = every radio is off, 0 = something is on.
void RadioAsync(HWND hwnd, UINT msg, int action);

}  // namespace mydock
