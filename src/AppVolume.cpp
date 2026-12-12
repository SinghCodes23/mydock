#include "AppVolume.h"

#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>
#include <functional>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
std::wstring ExeFromAppId(std::wstring id) {
    const size_t bang = id.rfind(L'!');
    if (bang != std::wstring::npos) id = id.substr(bang + 1);  // packaged app: "Pkg_hash!App"
    const size_t slash = id.find_last_of(L"\\/");
    if (slash != std::wstring::npos) id = id.substr(slash + 1);
    for (auto& c : id) c = (wchar_t)towlower(c);
    if (id.size() < 4 || id.compare(id.size() - 4, 4, L".exe") != 0) id += L".exe";
    return id;
}

std::wstring ProcessExe(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    wchar_t path[MAX_PATH * 2] = {};
    DWORD n = (DWORD)std::size(path);
    std::wstring out;
    if (QueryFullProcessImageNameW(h, 0, path, &n)) {
        out = path;
        const size_t slash = out.find_last_of(L"\\/");
        if (slash != std::wstring::npos) out = out.substr(slash + 1);
        for (auto& c : out) c = (wchar_t)towlower(c);
    }
    CloseHandle(h);
    return out;
}

// Calls fn for every audio session of the app; returns how many were found.
int ForEachSession(const std::wstring& appId, const std::function<void(IAudioSessionControl*)>& fn) {
    const std::wstring exe = ExeFromAppId(appId);
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return 0;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev))) return 0;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr.GetAddressOf())))) return 0;
    ComPtr<IAudioSessionEnumerator> list;
    int count = 0;
    if (FAILED(mgr->GetSessionEnumerator(&list)) || FAILED(list->GetCount(&count))) return 0;
    int found = 0;
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> ctl;
        if (FAILED(list->GetSession(i, &ctl))) continue;
        ComPtr<IAudioSessionControl2> ctl2;
        if (FAILED(ctl.As(&ctl2))) continue;
        DWORD pid = 0;
        if (FAILED(ctl2->GetProcessId(&pid)) || pid == 0) continue;
        if (ProcessExe(pid) != exe) continue;
        fn(ctl.Get());
        ++found;
    }
    return found;
}
}  // namespace

bool AppVolumeGet(const std::wstring& appId, float& out) {
    float best = -1.f;
    const int n = ForEachSession(appId, [&](IAudioSessionControl* c) {
        ComPtr<ISimpleAudioVolume> v;
        if (FAILED(c->QueryInterface(IID_PPV_ARGS(&v)))) return;
        float x = 0.f;
        BOOL mute = FALSE;
        if (SUCCEEDED(v->GetMasterVolume(&x))) {
            v->GetMute(&mute);
            best = std::max(best, mute ? 0.f : x);
        }
    });
    if (n == 0 || best < 0.f) return false;
    out = best;
    return true;
}

bool AppVolumeSet(const std::wstring& appId, float value) {
    value = std::clamp(value, 0.f, 1.f);
    return ForEachSession(appId, [&](IAudioSessionControl* c) {
               ComPtr<ISimpleAudioVolume> v;
               if (FAILED(c->QueryInterface(IID_PPV_ARGS(&v)))) return;
               v->SetMasterVolume(value, nullptr);
               v->SetMute(value <= 0.001f ? TRUE : FALSE, nullptr);
           }) > 0;
}

// ---- level meter (for the idle pill's bars)
struct AppMeter::Impl {
    std::vector<ComPtr<IAudioMeterInformation>> m;
};
AppMeter::AppMeter() : p_(new Impl) {}
AppMeter::~AppMeter() = default;
bool AppMeter::Open(const std::wstring& appId) {
    p_->m.clear();
    ForEachSession(appId, [&](IAudioSessionControl* c) {
        ComPtr<IAudioMeterInformation> mi;
        if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&mi)))) p_->m.push_back(mi);
    });
    return !p_->m.empty();
}
void AppMeter::Close() { p_->m.clear(); }
bool AppMeter::Ok() const { return !p_->m.empty(); }
float AppMeter::Peak() const {
    float best = 0.f;
    for (auto& m : p_->m) {
        float x = 0.f;
        if (SUCCEEDED(m->GetPeakValue(&x))) best = std::max(best, x);
    }
    return best;
}

// ---- microphone
namespace {
bool DefaultSpeakers(ComPtr<IAudioEndpointVolume>& ev) {
    ComPtr<IMMDeviceEnumerator> en;
    ComPtr<IMMDevice> dev;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) || !dev) return false;
    return SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(ev.GetAddressOf()))) && ev;
}

bool DefaultMic(ComPtr<IMMDevice>& dev) {
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
    return SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eCommunications, &dev)) && dev;
}
}  // namespace

MicInfo MicQuery() {
    MicInfo r;
    ComPtr<IMMDevice> dev;
    if (!DefaultMic(dev)) return r;
    r.present = true;
    ComPtr<IAudioEndpointVolume> ev;
    BOOL mute = FALSE;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(ev.GetAddressOf()))) && SUCCEEDED(ev->GetMute(&mute)))
        r.muted = mute != FALSE;
    ComPtr<IAudioSessionManager2> mgr;
    ComPtr<IAudioSessionEnumerator> list;
    int count = 0;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(mgr.GetAddressOf()))) &&
        SUCCEEDED(mgr->GetSessionEnumerator(&list)) && SUCCEEDED(list->GetCount(&count))) {
        for (int i = 0; i < count && !r.inUse; ++i) {
            ComPtr<IAudioSessionControl> ctl;
            ComPtr<IAudioSessionControl2> ctl2;
            AudioSessionState st = AudioSessionStateInactive;
            if (FAILED(list->GetSession(i, &ctl)) || FAILED(ctl.As(&ctl2)) || FAILED(ctl->GetState(&st))) continue;
            DWORD pid = 0;
            ctl2->GetProcessId(&pid);
            if (st == AudioSessionStateActive && ctl2->IsSystemSoundsSession() != S_OK && pid != GetCurrentProcessId()) r.inUse = true;
        }
    }
    return r;
}

bool MicToggleMute() {
    ComPtr<IMMDevice> dev;
    if (!DefaultMic(dev)) return false;
    ComPtr<IAudioEndpointVolume> ev;
    BOOL mute = FALSE;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(ev.GetAddressOf()))) || FAILED(ev->GetMute(&mute))) return false;
    return SUCCEEDED(ev->SetMute(!mute, nullptr));
}

SysVol SysVolumeGet() {
    SysVol r;
    ComPtr<IAudioEndpointVolume> ev;
    if (!DefaultSpeakers(ev)) return r;
    float l = 0.f;
    BOOL m = FALSE;
    if (FAILED(ev->GetMasterVolumeLevelScalar(&l))) return r;
    ev->GetMute(&m);
    r.ok = true;
    r.level = l;
    r.muted = m != FALSE;
    return r;
}

bool SysVolumeSet(float level) {
    ComPtr<IAudioEndpointVolume> ev;
    if (!DefaultSpeakers(ev)) return false;
    ev->SetMute(FALSE, nullptr);
    return SUCCEEDED(ev->SetMasterVolumeLevelScalar(std::clamp(level, 0.f, 1.f), nullptr));
}

bool SysMuteToggle() {
    ComPtr<IAudioEndpointVolume> ev;
    BOOL m = FALSE;
    if (!DefaultSpeakers(ev) || FAILED(ev->GetMute(&m))) return false;
    return SUCCEEDED(ev->SetMute(!m, nullptr));
}
