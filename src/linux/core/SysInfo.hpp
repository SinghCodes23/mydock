#pragma once

#include <cstdint>

namespace mydock::linux_app {

struct BatteryInfo {
    bool present = false;
    bool charging = false;
    bool onAc = false;
    int pct = 0;
};

struct AudioState {
    int volumePct = 50;
    bool muted = false;
    bool micMuted = false;
    bool available = false;
};

struct RadioState {
    bool wifiEnabled = false;
    bool wifiAvailable = false;
    bool btEnabled = false;
    bool btAvailable = false;
};

class SysInfo {
public:
    int CpuPercent();
    int RamPercent();
    BatteryInfo BatteryStatus();
    int BrightnessPercent();
    bool SetBrightnessPercent(int pct);
    AudioState GetAudioState();
    bool SetVolumePercent(int pct);
    bool ToggleMute();
    bool ToggleMicMute();
    RadioState GetRadioState();
    bool ToggleWifi();
    bool ToggleBluetooth();
    bool RunPowerCommand(int lcmd);

private:
    uint64_t prevTotal_ = 0;
    uint64_t prevIdle_ = 0;
    bool hasPrevCpu_ = false;
};

}  // namespace mydock::linux_app
