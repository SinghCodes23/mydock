#include "core/SysInfo.hpp"

#include "core/LauncherCore.hpp"

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace mydock::linux_app {
namespace {

std::string ReadSmallFile(const fs::path& path) {
    std::ifstream in(path);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string s = ss.str();
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) {
        s.pop_back();
    }
    return s;
}

bool WriteSmallFile(const fs::path& path, const std::string& content) {
    std::ofstream out(path);
    if (!out) return false;
    out << content;
    return out.good();
}

bool RunCommandCapture(const std::vector<std::string>& args, std::string& out, bool detach = false) {
    out.clear();
    if (args.empty()) return false;

    int pipefd[2]{-1, -1};
    if (!detach && ::pipe(pipefd) != 0) return false;

    const pid_t pid = ::fork();
    if (pid < 0) {
        if (!detach) {
            ::close(pipefd[0]);
            ::close(pipefd[1]);
        }
        return false;
    }

    if (pid == 0) {
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            (void)::dup2(devnull, STDERR_FILENO);
            if (detach) (void)::dup2(devnull, STDOUT_FILENO);
            ::close(devnull);
        }
        if (!detach) {
            ::close(pipefd[0]);
            (void)::dup2(pipefd[1], STDOUT_FILENO);
            ::close(pipefd[1]);
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }

    if (detach) {
        int status = 0;
        (void)::waitpid(pid, &status, 0);
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    ::close(pipefd[1]);
    char buf[1024];
    for (;;) {
        const ssize_t n = ::read(pipefd[0], buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        if (out.size() < 65536) {
            out.append(buf, static_cast<size_t>(n));
        }
    }
    ::close(pipefd[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool CommandExists(const char* name) {
    if (!name || !*name) return false;
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv || !*pathEnv) return false;
    std::string_view p(pathEnv);
    size_t pos = 0;
    while (pos <= p.size()) {
        size_t colon = p.find(':', pos);
        if (colon == std::string_view::npos) colon = p.size();
        if (colon > pos) {
            const fs::path candidate = fs::path(p.substr(pos, colon - pos)) / name;
            if (::access(candidate.c_str(), X_OK) == 0) return true;
        }
        pos = colon + 1;
    }
    return false;
}

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool ParseWpctlVolume(const std::string& output, int& volumePct, bool& muted) {
    const size_t pos = output.find("Volume:");
    if (pos == std::string::npos) return false;
    char* end = nullptr;
    const double v = std::strtod(output.c_str() + pos + 7, &end);
    if (end == output.c_str() + pos + 7) return false;
    volumePct = std::clamp(static_cast<int>(std::lround(v * 100.0)), 0, 150);
    muted = (output.find("[MUTED]") != std::string::npos);
    return true;
}

bool ParsePactlVolume(const std::string& output, int& volumePct) {
    const size_t pctPos = output.find('%');
    if (pctPos == std::string::npos) return false;
    size_t start = pctPos;
    while (start > 0 && std::isdigit(static_cast<unsigned char>(output[start - 1]))) --start;
    if (start == pctPos) return false;
    volumePct = std::clamp(std::atoi(output.substr(start, pctPos - start).c_str()), 0, 150);
    return true;
}

fs::path FirstBacklightDir() {
    std::error_code ec;
    const fs::path root("/sys/class/backlight");
    if (!fs::is_directory(root, ec) || ec) return {};
    for (const auto& entry : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        return entry.path();
    }
    return {};
}

}  // namespace

int SysInfo::CpuPercent() {
    std::ifstream in("/proc/stat");
    if (!in) return 0;
    std::string label;
    uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    if (!(in >> label >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal)) {
        return 0;
    }
    if (label != "cpu") return 0;

    const uint64_t idleAll = idle + iowait;
    const uint64_t total = user + nice + system + idle + iowait + irq + softirq + steal;

    if (!hasPrevCpu_) {
        prevTotal_ = total;
        prevIdle_ = idleAll;
        hasPrevCpu_ = true;
        return 0;
    }

    const uint64_t dTotal = (total >= prevTotal_) ? (total - prevTotal_) : 0;
    const uint64_t dIdle = (idleAll >= prevIdle_) ? (idleAll - prevIdle_) : 0;
    prevTotal_ = total;
    prevIdle_ = idleAll;

    if (dTotal == 0) return 0;
    const uint64_t busy = (dTotal >= dIdle) ? (dTotal - dIdle) : 0;
    return std::clamp(static_cast<int>((busy * 100ULL) / dTotal), 0, 100);
}

int SysInfo::RamPercent() {
    std::ifstream in("/proc/meminfo");
    if (!in) return 0;

    uint64_t memTotal = 0;
    uint64_t memAvailable = 0;
    uint64_t memFree = 0;
    uint64_t buffers = 0;
    uint64_t cached = 0;
    bool hasAvailable = false;

    std::string key;
    uint64_t val = 0;
    std::string unit;
    while (in >> key >> val) {
        std::getline(in, unit);
        if (key == "MemTotal:") memTotal = val;
        else if (key == "MemAvailable:") { memAvailable = val; hasAvailable = true; }
        else if (key == "MemFree:") memFree = val;
        else if (key == "Buffers:") buffers = val;
        else if (key == "Cached:") cached = val;
    }

    if (memTotal == 0) return 0;
    const uint64_t avail = hasAvailable ? memAvailable : (memFree + buffers + cached);
    const uint64_t used = (memTotal >= avail) ? (memTotal - avail) : 0;
    return std::clamp(static_cast<int>((used * 100ULL) / memTotal), 0, 100);
}

BatteryInfo SysInfo::BatteryStatus() {
    BatteryInfo info;
    std::error_code ec;
    const fs::path root("/sys/class/power_supply");
    if (!fs::is_directory(root, ec) || ec) return info;

    for (const auto& entry : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        const std::string type = ToLowerAscii(ReadSmallFile(entry.path() / "type"));
        if (type == "battery" && !info.present) {
            const std::string cap = ReadSmallFile(entry.path() / "capacity");
            const std::string status = ToLowerAscii(ReadSmallFile(entry.path() / "status"));
            if (!cap.empty()) {
                info.present = true;
                info.pct = std::clamp(std::atoi(cap.c_str()), 0, 100);
                info.charging = (status == "charging");
                if (status == "charging" || status == "full") info.onAc = true;
            }
        } else if (type == "mains" || type == "usb") {
            if (ReadSmallFile(entry.path() / "online") == "1") {
                info.onAc = true;
            }
        }
    }
    return info;
}

int SysInfo::BrightnessPercent() {
    if (const fs::path dir = FirstBacklightDir(); !dir.empty()) {
        const long maxVal = std::atol(ReadSmallFile(dir / "max_brightness").c_str());
        const long curVal = std::atol(ReadSmallFile(dir / "brightness").c_str());
        if (maxVal > 0) {
            return std::clamp(static_cast<int>(std::lround(100.0 * static_cast<double>(curVal) / static_cast<double>(maxVal))), 0, 100);
        }
    }

    if (CommandExists("brightnessctl")) {
        std::string curOut;
        std::string maxOut;
        if (RunCommandCapture({"brightnessctl", "get"}, curOut) &&
            RunCommandCapture({"brightnessctl", "max"}, maxOut)) {
            const long curVal = std::atol(curOut.c_str());
            const long maxVal = std::atol(maxOut.c_str());
            if (maxVal > 0) {
                return std::clamp(static_cast<int>(std::lround(100.0 * static_cast<double>(curVal) / static_cast<double>(maxVal))), 0, 100);
            }
        }
    }
    return -1;
}

bool SysInfo::SetBrightnessPercent(int pct) {
    pct = std::clamp(pct, 1, 100);
    if (const fs::path dir = FirstBacklightDir(); !dir.empty()) {
        const long maxVal = std::atol(ReadSmallFile(dir / "max_brightness").c_str());
        if (maxVal > 0) {
            const long raw = std::clamp(static_cast<long>(std::lround(static_cast<double>(maxVal) * pct / 100.0)), 1L, maxVal);
            if (WriteSmallFile(dir / "brightness", std::to_string(raw) + "\n")) return true;
        }
    }
    if (CommandExists("brightnessctl")) {
        std::string out;
        return RunCommandCapture({"brightnessctl", "set", std::to_string(pct) + "%"}, out);
    }
    return false;
}

AudioState SysInfo::GetAudioState() {
    AudioState st;
    std::string out;
    if (CommandExists("wpctl")) {
        if (RunCommandCapture({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"}, out)) {
            if (ParseWpctlVolume(out, st.volumePct, st.muted)) st.available = true;
        }
        std::string micOut;
        if (RunCommandCapture({"wpctl", "get-volume", "@DEFAULT_AUDIO_SOURCE@"}, micOut)) {
            int dummy = 0;
            (void)ParseWpctlVolume(micOut, dummy, st.micMuted);
        }
        if (st.available) return st;
    }

    if (CommandExists("pactl")) {
        if (RunCommandCapture({"pactl", "get-sink-volume", "@DEFAULT_SINK@"}, out) &&
            ParsePactlVolume(out, st.volumePct)) {
            st.available = true;
        }
        std::string muteOut;
        if (RunCommandCapture({"pactl", "get-sink-mute", "@DEFAULT_SINK@"}, muteOut)) {
            st.muted = (ToLowerAscii(muteOut).find("yes") != std::string::npos);
        }
        std::string micOut;
        if (RunCommandCapture({"pactl", "get-source-mute", "@DEFAULT_SOURCE@"}, micOut)) {
            st.micMuted = (ToLowerAscii(micOut).find("yes") != std::string::npos);
        }
    }
    return st;
}

bool SysInfo::SetVolumePercent(int pct) {
    pct = std::clamp(pct, 0, 150);
    std::string out;
    if (CommandExists("wpctl")) {
        return RunCommandCapture({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", std::to_string(pct) + "%"}, out);
    }
    if (CommandExists("pactl")) {
        return RunCommandCapture({"pactl", "set-sink-volume", "@DEFAULT_SINK@", std::to_string(pct) + "%"}, out);
    }
    return false;
}

bool SysInfo::ToggleMute() {
    std::string out;
    if (CommandExists("wpctl")) {
        return RunCommandCapture({"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"}, out);
    }
    if (CommandExists("pactl")) {
        return RunCommandCapture({"pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle"}, out);
    }
    return false;
}

bool SysInfo::ToggleMicMute() {
    std::string out;
    if (CommandExists("wpctl")) {
        return RunCommandCapture({"wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "toggle"}, out);
    }
    if (CommandExists("pactl")) {
        return RunCommandCapture({"pactl", "set-source-mute", "@DEFAULT_SOURCE@", "toggle"}, out);
    }
    return false;
}

RadioState SysInfo::GetRadioState() {
    RadioState rs;
    std::string out;
    if (CommandExists("nmcli") && RunCommandCapture({"nmcli", "radio", "wifi"}, out)) {
        const std::string low = ToLowerAscii(out);
        if (low.find("enabled") != std::string::npos || low.find("disabled") != std::string::npos) {
            rs.wifiAvailable = true;
            rs.wifiEnabled = (low.find("enabled") != std::string::npos);
        }
    }

    if (CommandExists("bluetoothctl") && RunCommandCapture({"bluetoothctl", "show"}, out)) {
        const std::string low = ToLowerAscii(out);
        if (low.find("powered:") != std::string::npos) {
            rs.btAvailable = true;
            rs.btEnabled = (low.find("powered: yes") != std::string::npos);
        }
    } else if (CommandExists("rfkill") && RunCommandCapture({"rfkill", "list", "bluetooth"}, out)) {
        const std::string low = ToLowerAscii(out);
        if (!low.empty()) {
            rs.btAvailable = true;
            rs.btEnabled = (low.find("soft blocked: yes") == std::string::npos &&
                            low.find("hard blocked: yes") == std::string::npos);
        }
    }
    return rs;
}

bool SysInfo::ToggleWifi() {
    const RadioState rs = GetRadioState();
    if (!rs.wifiAvailable || !CommandExists("nmcli")) return false;
    std::string out;
    return RunCommandCapture({"nmcli", "radio", "wifi", rs.wifiEnabled ? "off" : "on"}, out);
}

bool SysInfo::ToggleBluetooth() {
    const RadioState rs = GetRadioState();
    if (!rs.btAvailable) return false;
    std::string out;
    if (CommandExists("bluetoothctl")) {
        return RunCommandCapture({"bluetoothctl", "power", rs.btEnabled ? "off" : "on"}, out);
    }
    if (CommandExists("rfkill")) {
        return RunCommandCapture({"rfkill", rs.btEnabled ? "block" : "unblock", "bluetooth"}, out);
    }
    return false;
}

bool SysInfo::RunPowerCommand(int lcmd) {
    std::string out;
    switch (lcmd) {
        case kCmdLock:
            if (CommandExists("loginctl")) {
                return RunCommandCapture({"loginctl", "lock-session"}, out);
            }
            return false;
        case kCmdSleep:
            if (CommandExists("systemctl")) {
                return RunCommandCapture({"systemctl", "suspend"}, out);
            }
            return false;
        case kCmdRestart:
            if (CommandExists("systemctl")) {
                return RunCommandCapture({"systemctl", "reboot"}, out);
            }
            return false;
        case kCmdShutdown:
            if (CommandExists("systemctl")) {
                return RunCommandCapture({"systemctl", "poweroff"}, out);
            }
            return false;
        default:
            return false;
    }
}

}  // namespace mydock::linux_app
