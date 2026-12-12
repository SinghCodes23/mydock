#include "Radios.h"

#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Networking.NetworkOperators.h>

namespace mydock {

using namespace winrt;
using namespace Windows::Devices::Radios;
using Windows::Foundation::Collections::IVectorView;

// One radio kind: look at its state (and flip it when `toggle`). Called only on a worker thread, where .get() is fine.
static int Look(const IVectorView<Radio>& radios, RadioKind kind, bool toggle) {
    bool found = false, anyOn = false;
    for (const Radio& r : radios)
        if (r.Kind() == kind) {
            found = true;
            anyOn = anyOn || r.State() == RadioState::On;
        }
    if (!found) return -1;
    if (toggle) {
        for (const Radio& r : radios)
            if (r.Kind() == kind) r.SetStateAsync(anyOn ? RadioState::Off : RadioState::On).get();
        anyOn = !anyOn;
    }
    return anyOn ? 1 : 0;
}

static std::mutex g_airMtx;
static std::vector<std::wstring> g_wasOn;  // the radios that airplane mode switched off (to bring back the same ones)

// 1 = every radio is off, 0 = one is on, -1 = no radios at all
static int AirState(const IVectorView<Radio>& radios) {
    bool any = false, on = false;
    for (const Radio& r : radios) {
        any = true;
        on = on || r.State() == RadioState::On;
    }
    return !any ? -1 : on ? 0 : 1;
}

// Mobile hotspot (share this PC's internet connection). 1 on, 0 off, -1 this PC cannot, -3 failed. Worker thread only.
static int HotspotState(bool toggle) {
    using namespace Windows::Networking::Connectivity;
    using namespace Windows::Networking::NetworkOperators;
    try {
        const auto profile = NetworkInformation::GetInternetConnectionProfile();
        if (!profile) return toggle ? -3 : -1;  // no connection to share
        const auto mgr = NetworkOperatorTetheringManager::CreateFromConnectionProfile(profile);
        if (toggle) {
            const bool on = mgr.TetheringOperationalState() == TetheringOperationalState::On;
            const auto res = on ? mgr.StopTetheringAsync().get() : mgr.StartTetheringAsync().get();
            if (res.Status() != TetheringOperationStatus::Success) return -3;
        }
        return mgr.TetheringOperationalState() == TetheringOperationalState::On ? 1 : 0;
    } catch (...) {
        return toggle ? -3 : -1;
    }
}

void RadioAsync(HWND hwnd, UINT msg, int action) {
    std::thread([hwnd, msg, action] {
        int wifi = -3, bt = -3, air = -3;
        if (action == kRadioToggleHotspot) {
            try { init_apartment(apartment_type::multi_threaded); } catch (...) {}
            PostMessageW(hwnd, msg, (WPARAM)(3 | 0x10), (LPARAM)HotspotState(true));
            return;
        }
        try {
            init_apartment(apartment_type::multi_threaded);
            const auto access = Radio::RequestAccessAsync().get();
            if (access != RadioAccessStatus::Allowed) {
                wifi = bt = -2;
            } else {
                const auto radios = Radio::GetRadiosAsync().get();
                if (action == kRadioToggleAll) {
                    std::lock_guard<std::mutex> g(g_airMtx);
                    if (AirState(radios) == 0) {  // something is on: switch everything off, remember what was on
                        g_wasOn.clear();
                        for (const Radio& r : radios)
                            if (r.State() == RadioState::On) g_wasOn.push_back(std::wstring(r.Name().c_str()));
                        for (const Radio& r : radios)
                            if (r.State() == RadioState::On) r.SetStateAsync(RadioState::Off).get();
                    } else {  // all off: bring back the ones we switched off (Wi-Fi and Bluetooth if we do not know)
                        for (const Radio& r : radios) {
                            bool want = false;
                            if (g_wasOn.empty()) want = r.Kind() == RadioKind::WiFi || r.Kind() == RadioKind::Bluetooth;
                            else for (const auto& n : g_wasOn) if (n == r.Name().c_str()) want = true;
                            if (want && r.State() == RadioState::Off) r.SetStateAsync(RadioState::On).get();
                        }
                        g_wasOn.clear();
                    }
                }
                wifi = Look(radios, RadioKind::WiFi, action == kRadioToggleWifi);
                bt = Look(radios, RadioKind::Bluetooth, action == kRadioToggleBt);
                air = AirState(radios);
            }
        } catch (...) {}
        if (action != kRadioToggleBt) PostMessageW(hwnd, msg, (WPARAM)(0 | (action == kRadioToggleWifi ? 0x10 : 0)), (LPARAM)wifi);
        if (action != kRadioToggleWifi) PostMessageW(hwnd, msg, (WPARAM)(1 | (action == kRadioToggleBt ? 0x10 : 0)), (LPARAM)bt);
        if (action == kRadioQuery || action == kRadioToggleAll) PostMessageW(hwnd, msg, (WPARAM)(2 | (action == kRadioToggleAll ? 0x10 : 0)), (LPARAM)air);
        if (action == kRadioQuery) PostMessageW(hwnd, msg, (WPARAM)3, (LPARAM)HotspotState(false));
    }).detach();
}

}  // namespace mydock
