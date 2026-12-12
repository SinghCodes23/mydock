#include "SysControl.h"

#include <endpointvolume.h>
#include <propidl.h>
#include <propsys.h>
#include <propkey.h>  // (defines DEFINE_PROPERTYKEY, which the next header needs)
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <powrprof.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <wbemidl.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace mydock {

int CpuPercent() {
    static ULONGLONG pi = 0, pk = 0, pu = 0;
    FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return 0;
    auto v = [](const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
    const ULONGLONG ni = v(i), nk = v(k), nu = v(u);
    int r = 0;
    if (pk || pu) {
        const ULONGLONG di = ni - pi, dk = nk - pk, du = nu - pu, tot = dk + du;  // kernel time includes idle
        if (tot > 0) r = (int)std::clamp<ULONGLONG>((tot - di) * 100 / tot, 0, 100);
    }
    pi = ni; pk = nk; pu = nu;
    return r;
}

int RamPercent() {
    MEMORYSTATUSEX m{sizeof(m)};
    return GlobalMemoryStatusEx(&m) ? (int)m.dwMemoryLoad : 0;
}

static const GUID kHigh = {0x8c5e7fda, 0xe8bf, 0x4a96, {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c}};
static const GUID kBalanced = {0x381b4222, 0xf694, 0x41f0, {0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xbc, 0x5e}};

bool PowerSaveActive(GUID& out) {
    GUID* g = nullptr;
    if (PowerGetActiveScheme(nullptr, &g) != ERROR_SUCCESS || !g) return false;
    out = *g;
    LocalFree(g);
    return true;
}

bool PowerRestore(const GUID& g) { return PowerSetActiveScheme(nullptr, &g) == ERROR_SUCCESS; }

bool PowerIsHigh() {
    GUID g{};
    return PowerSaveActive(g) && IsEqualGUID(g, kHigh);
}

bool PowerSetHigh(bool high) { return PowerSetActiveScheme(nullptr, high ? &kHigh : &kBalanced) == ERROR_SUCCESS; }

void KeepAwake(bool on) {
    SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
}

// ---- output device: Windows has no public call to change the default, this is the interface every sound switcher uses
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) IPolicyConfigX : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
// Older layout (Vista / Windows 7 style): no ResetDeviceFormat. Some builds only answer to this one.
struct __declspec(uuid("568b9108-44bf-40b4-9006-86afe5b5a620")) IPolicyConfigVistaX : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
static const CLSID kCLSID_PolicyConfigVista = {0x294935ce, 0xf637, 0x4e7c, {0xa4, 0x1b, 0xab, 0x25, 0x54, 0x60, 0xb8, 0x62}};
static const CLSID kCLSID_PolicyConfig = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
static const IID kIID_PolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xf8}};

bool NextOutputDevice(std::wstring& name) {
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return false;
    ComPtr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) || !col) return false;
    UINT n = 0;
    col->GetCount(&n);
    if (n < 2) return false;
    ComPtr<IMMDevice> def;
    std::wstring defId;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &def)) && def) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(def->GetId(&id)) && id) { defId = id; CoTaskMemFree(id); }
    }
    UINT at = 0;
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> d;
        LPWSTR id = nullptr;
        if (FAILED(col->Item(i, &d)) || FAILED(d->GetId(&id)) || !id) continue;
        if (defId == id) at = i;
        CoTaskMemFree(id);
    }
    ComPtr<IMMDevice> next;
    if (FAILED(col->Item((at + 1) % n, &next)) || !next) return false;
    LPWSTR nid = nullptr;
    if (FAILED(next->GetId(&nid)) || !nid) return false;
    const std::wstring target = nid;
    CoTaskMemFree(nid);
    ComPtr<IPolicyConfigX> pc;
    if (FAILED(CoCreateInstance(kCLSID_PolicyConfig, nullptr, CLSCTX_ALL, kIID_PolicyConfig, reinterpret_cast<void**>(pc.GetAddressOf()))) || !pc) return false;
    bool ok = true;
    for (ERole r : {eConsole, eMultimedia, eCommunications}) ok = SUCCEEDED(pc->SetDefaultEndpoint(target.c_str(), r)) && ok;
    ComPtr<IPropertyStore> ps;
    if (SUCCEEDED(next->OpenPropertyStore(STGM_READ, &ps)) && ps) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) name = pv.pwszVal;
        PropVariantClear(&pv);
    }
    return ok;
}

// ---- apps and their memory
static std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

struct EnumCtx { std::map<DWORD, std::wstring> titles; };

std::vector<AppMem> TopApps(size_t n) {
    EnumCtx ctx;
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(l);
        if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
        if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
        wchar_t t[160];
        const int len = GetWindowTextW(h, t, 160);
        if (len <= 0) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid && !c->titles.count(pid)) c->titles[pid] = std::wstring(t, (size_t)len);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    std::map<std::wstring, AppMem> by;  // an app's processes (a browser has many) add up
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return {};
    PROCESSENTRY32W pe{sizeof(pe)};
    const DWORD self = GetCurrentProcessId();
    std::map<std::wstring, bool> hasWin;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (ctx.titles.count(pe.th32ProcessID)) hasWin[Lower(pe.szExeFile)] = true;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        const std::wstring exe = Lower(pe.szExeFile);
        if (!hasWin.count(exe) || pe.th32ProcessID == self) continue;
        if (exe == L"explorer.exe" || exe == L"dwm.exe" || exe == L"textinputhost.exe" || exe == L"applicationframehost.exe") continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        PROCESS_MEMORY_COUNTERS pmc{sizeof(pmc)};
        if (GetProcessMemoryInfo(p, &pmc, sizeof(pmc))) {
            AppMem& a = by[exe];
            a.exe = exe;
            a.mb += (unsigned)(pmc.WorkingSetSize / (1024 * 1024));
            auto t = ctx.titles.find(pe.th32ProcessID);
            if (a.title.empty() && t != ctx.titles.end()) a.title = t->second;
        }
        CloseHandle(p);
    }
    CloseHandle(snap);
    std::vector<AppMem> v;
    for (auto& kv : by) {
        AppMem a = kv.second;
        std::wstring nm = a.exe;
        if (nm.size() > 4) nm.erase(nm.size() - 4);  // "chrome.exe" -> "chrome"
        if (!nm.empty()) nm[0] = (wchar_t)towupper(nm[0]);
        a.title = nm;
        v.push_back(a);
    }
    std::sort(v.begin(), v.end(), [](const AppMem& x, const AppMem& y) { return x.mb > y.mb; });
    if (v.size() > n) v.resize(n);
    return v;
}

void CloseApp(const std::wstring& exe) {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (Lower(pe.szExeFile) == exe) pids.push_back(pe.th32ProcessID);
    CloseHandle(snap);
    struct Ctx { std::vector<DWORD>* p; } c{&pids};
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(l);
        if (!IsWindowVisible(h)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (std::find(c->p->begin(), c->p->end(), pid) != c->p->end()) PostMessageW(h, WM_CLOSE, 0, 0);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&c));
}


// ---- battery
BatteryInfo BatteryStatus() {
    BatteryInfo b;
    SYSTEM_POWER_STATUS s{};
    if (!GetSystemPowerStatus(&s)) return b;
    b.onAc = s.ACLineStatus == 1;
    if (s.BatteryFlag == 128 || s.BatteryFlag == 255) return b;  // no battery / unknown
    b.present = true;
    b.pct = s.BatteryLifePercent <= 100 ? (int)s.BatteryLifePercent : 0;
    b.charging = (s.BatteryFlag & 8) != 0 || (s.ACLineStatus == 1 && b.pct < 100);
    return b;
}

// ---- power mode (the Windows 11 "overlay" scheme: the Power mode drop-down in Settings)
namespace {
const GUID kOvEff = {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}};
const GUID kOvBal = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};
const GUID kOvBetter = {0x3af9b8d9, 0x7c97, 0x431d, {0xad, 0x78, 0x34, 0xa8, 0xbf, 0xea, 0x43, 0x9f}};
const GUID kOvBest = {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};
using PFN_GetOv = DWORD(WINAPI*)(GUID*);
using PFN_SetOv = DWORD(WINAPI*)(GUID);
HMODULE PowrProf() {
    static HMODULE h = LoadLibraryW(L"powrprof.dll");
    return h;
}
}  // namespace

int PowerModeGet() {
    auto fn = reinterpret_cast<PFN_GetOv>(GetProcAddress(PowrProf(), "PowerGetEffectiveOverlayScheme"));
    if (!fn) return -1;
    GUID g{};
    if (fn(&g) != ERROR_SUCCESS) return -1;
    if (IsEqualGUID(g, kOvEff)) return 0;
    if (IsEqualGUID(g, kOvBetter)) return 2;
    if (IsEqualGUID(g, kOvBest)) return 3;
    return 1;
}

bool PowerModeSet(int mode) {
    auto fn = reinterpret_cast<PFN_SetOv>(GetProcAddress(PowrProf(), "PowerSetActiveOverlayScheme"));
    if (!fn) return false;
    const GUID& g = mode == 0 ? kOvEff : mode == 2 ? kOvBetter : mode == 3 ? kOvBest : kOvBal;
    return fn(g) == ERROR_SUCCESS;
}

// ---- brightness (WMI; laptop screens only)
namespace {
std::mutex g_brMtx;
bool g_brBusy = false;
int g_brPending = -2;

// set >= 0: set it; set < 0: read. Returns false when there is no controllable screen. `cur` = the level.
bool WmiBrightness(int set, int& cur) {
    ComPtr<IWbemLocator> loc;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc)))) return false;
    ComPtr<IWbemServices> svc;
    BSTR ns = SysAllocString(L"ROOT\\WMI");
    const HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
    SysFreeString(ns);
    if (FAILED(hr) || !svc) return false;
    CoSetProxyBlanket(svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    BSTR wql = SysAllocString(L"WQL");
    bool ok = false;
    if (set >= 0) {
        BSTR q = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
        ComPtr<IEnumWbemClassObject> en;
        if (SUCCEEDED(svc->ExecQuery(wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            ComPtr<IWbemClassObject> obj;
            ULONG n = 0;
            if (en->Next(5000, 1, &obj, &n) == S_OK && n) {
                VARIANT path;
                VariantInit(&path);
                if (SUCCEEDED(obj->Get(L"__PATH", 0, &path, nullptr, nullptr)) && path.vt == VT_BSTR) {
                    ComPtr<IWbemClassObject> cls, inSig, in;
                    BSTR cn = SysAllocString(L"WmiMonitorBrightnessMethods");
                    if (SUCCEEDED(svc->GetObject(cn, 0, nullptr, &cls, nullptr)) && cls && SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &inSig, nullptr)) && inSig &&
                        SUCCEEDED(inSig->SpawnInstance(0, &in)) && in) {
                        VARIANT v;
                        VariantInit(&v);
                        v.vt = VT_I4;
                        v.lVal = 0;
                        in->Put(L"Timeout", 0, &v, 0);
                        v.vt = VT_UI1;
                        v.bVal = (BYTE)std::clamp(set, 0, 100);
                        in->Put(L"Brightness", 0, &v, 0);
                        BSTR mn = SysAllocString(L"WmiSetBrightness");
                        ok = SUCCEEDED(svc->ExecMethod(path.bstrVal, mn, 0, nullptr, in.Get(), nullptr, nullptr));
                        SysFreeString(mn);
                    }
                    SysFreeString(cn);
                }
                VariantClear(&path);
            }
        }
        SysFreeString(q);
        cur = set;
    } else {
        BSTR q = SysAllocString(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
        ComPtr<IEnumWbemClassObject> en;
        if (SUCCEEDED(svc->ExecQuery(wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            ComPtr<IWbemClassObject> obj;
            ULONG n = 0;
            if (en->Next(5000, 1, &obj, &n) == S_OK && n) {
                VARIANT v;
                VariantInit(&v);
                if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr)) && (v.vt == VT_UI1 || v.vt == VT_I4)) {
                    cur = v.vt == VT_UI1 ? (int)v.bVal : (int)v.lVal;
                    ok = true;
                }
                VariantClear(&v);
            }
        }
        SysFreeString(q);
    }
    SysFreeString(wql);
    return ok;
}
}  // namespace

void BrightnessAsync(HWND hwnd, UINT msg, int pct) {
    {
        std::lock_guard<std::mutex> g(g_brMtx);
        g_brPending = pct < 0 ? -1 : std::min(pct, 100);
        if (g_brBusy) return;  // the running worker picks the newest value up
        g_brBusy = true;
    }
    std::thread([hwnd, msg] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            int p;
            {
                std::lock_guard<std::mutex> g(g_brMtx);
                p = g_brPending;
                g_brPending = -2;
                if (p == -2) { g_brBusy = false; break; }
            }
            int cur = -1;
            if (!WmiBrightness(p, cur)) cur = -1;
            PostMessageW(hwnd, msg, (WPARAM)(cur + 1), 0);
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }).detach();
}

// ---- output devices
std::vector<OutDev> OutputDevices() {
    std::vector<OutDev> out;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return out;
    ComPtr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) || !col) return out;
    std::wstring defId;
    ComPtr<IMMDevice> def;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &def)) && def) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(def->GetId(&id)) && id) { defId = id; CoTaskMemFree(id); }
    }
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> d;
        LPWSTR id = nullptr;
        if (FAILED(col->Item(i, &d)) || FAILED(d->GetId(&id)) || !id) continue;
        OutDev o;
        o.id = id;
        CoTaskMemFree(id);
        o.isDefault = o.id == defId;
        ComPtr<IPropertyStore> ps;
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) o.name = pv.pwszVal;
            PropVariantClear(&pv);
        }
        if (o.name.empty()) o.name = L"Sound device";
        out.push_back(std::move(o));
    }
    return out;
}

bool SetDefaultOutput(const std::wstring& id, long* hrOut) {
    long hr = E_FAIL;
    {   // Windows 10 / 11 layout
        ComPtr<IPolicyConfigX> pc;
        hr = CoCreateInstance(kCLSID_PolicyConfig, nullptr, CLSCTX_ALL, kIID_PolicyConfig, reinterpret_cast<void**>(pc.GetAddressOf()));
        if (SUCCEEDED(hr) && pc) {
            hr = pc->SetDefaultEndpoint(id.c_str(), eConsole);  // the one that matters; the other two are best effort
            if (SUCCEEDED(hr)) {
                pc->SetDefaultEndpoint(id.c_str(), eMultimedia);
                pc->SetDefaultEndpoint(id.c_str(), eCommunications);
                if (hrOut) *hrOut = 0;
                return true;
            }
        }
    }
    {   // older layout
        ComPtr<IPolicyConfigVistaX> pv;
        const long hr2 = CoCreateInstance(kCLSID_PolicyConfigVista, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfigVistaX), reinterpret_cast<void**>(pv.GetAddressOf()));
        if (SUCCEEDED(hr2) && pv) {
            const long r = pv->SetDefaultEndpoint(id.c_str(), eConsole);
            if (SUCCEEDED(r)) {
                pv->SetDefaultEndpoint(id.c_str(), eMultimedia);
                pv->SetDefaultEndpoint(id.c_str(), eCommunications);
                if (hrOut) *hrOut = 0;
                return true;
            }
        }
    }
    if (hrOut) *hrOut = hr;
    return false;
}

void SendWinChord(bool ctrl, WORD vk) {
    INPUT in[8] = {};
    int n = 0;
    auto key = [&](WORD k, bool up) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = k;
        in[n].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        ++n;
    };
    key(VK_LWIN, false);
    if (ctrl) key(VK_CONTROL, false);
    key(vk, false);
    key(vk, true);
    if (ctrl) key(VK_CONTROL, true);
    key(VK_LWIN, true);
    SendInput((UINT)n, in, sizeof(INPUT));
}

}  // namespace mydock
