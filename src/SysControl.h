#pragma once
// Small system helpers for the Control Center slide. Everything here is called on a click, or about once a second
// while that slide is on screen; nothing runs in the background.
#include <windows.h>

#include <string>
#include <vector>

namespace mydock {

int CpuPercent();   // since the previous call (first call returns 0)
int RamPercent();   // memory in use, 0..100

// Power plan: true while "High performance" is the active plan.
bool PowerIsHigh();
bool PowerSetHigh(bool high);  // false when the PC has no such plan
bool PowerSaveActive(GUID& out);
bool PowerRestore(const GUID& g);

// Keep the screen and PC awake while mydock runs (the effect ends with the process).
void KeepAwake(bool on);

// Cycle the default sound output to the next active device. Returns its name. Uses Windows' own (undocumented but
// widely used) policy interface; false when it is not available on this PC.
bool NextOutputDevice(std::wstring& name);

// Battery: present = false on a desktop. pct 0..100.
struct BatteryInfo { bool present = false, charging = false, onAc = false; int pct = 0; };
BatteryInfo BatteryStatus();

// Windows 11 power mode (the slider in Settings > System > Power): 0 best efficiency, 1 balanced, 2 better performance,
// 3 best performance. -1 / false when this Windows has no such setting. Changing it does not create or change a power plan.
int PowerModeGet();
bool PowerModeSet(int mode);

// Laptop screen brightness through WMI, on a worker thread. pct < 0 = just look. The answer is posted to hwnd as `msg`
// with wParam = percent + 1 (0 = this PC has no controllable built-in screen). Only the newest request is kept.
void BrightnessAsync(HWND hwnd, UINT msg, int pct);

struct OutDev { std::wstring id, name; bool isDefault = false; };
std::vector<OutDev> OutputDevices();          // active sound outputs
bool SetDefaultOutput(const std::wstring& id, long* hr = nullptr); // makes it the default for apps, media and calls

void SendWinChord(bool ctrl, WORD vk);         // Win+K, Win+P, Win+Ctrl+L ...

struct AppMem { std::wstring exe, title; unsigned mb = 0; };
std::vector<AppMem> TopApps(size_t n);       // apps with a visible window, most memory first
void CloseApp(const std::wstring& exe);      // asks every window of that app to close (it may ask to save)

}  // namespace mydock
