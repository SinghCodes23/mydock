#include "core/TimerEngine.hpp"

#include <algorithm>
#include <cstdio>

namespace mydock::linux_app {
namespace {

constexpr int64_t kAlertTimeoutMs = 5LL * 60000LL;

std::string FormatCountdown(int64_t ms, bool plusPrefix) {
    if (ms < 0) ms = 0;
    const int64_t totalSec = plusPrefix ? (ms / 1000LL) : ((ms + 999LL) / 1000LL);
    const int64_t h = totalSec / 3600LL;
    const int64_t m = (totalSec % 3600LL) / 60LL;
    const int64_t s = totalSec % 60LL;
    char buf[48];
    const char* sign = plusPrefix ? "+" : "";
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%s%lld:%02lld:%02lld", sign,
                      static_cast<long long>(h),
                      static_cast<long long>(m),
                      static_cast<long long>(s));
    } else {
        std::snprintf(buf, sizeof(buf), "%s%lld:%02lld", sign,
                      static_cast<long long>(m),
                      static_cast<long long>(s));
    }
    return buf;
}

std::string FormatStopwatch(int64_t ms) {
    if (ms < 0) ms = 0;
    const int64_t totalSec = ms / 1000LL;
    const int64_t tenths = (ms % 1000LL) / 100LL;
    const int64_t h = totalSec / 3600LL;
    const int64_t m = (totalSec % 3600LL) / 60LL;
    const int64_t s = totalSec % 60LL;
    char buf[48];
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld",
                      static_cast<long long>(h),
                      static_cast<long long>(m),
                      static_cast<long long>(s));
    } else {
        std::snprintf(buf, sizeof(buf), "%02lld:%02lld.%lld",
                      static_cast<long long>(m),
                      static_cast<long long>(s),
                      static_cast<long long>(tenths));
    }
    return buf;
}

std::string FormatDigitBuf(const std::string& raw) {
    std::string d = raw;
    if (d.size() > 6) d.erase(0, d.size() - 6);
    while (d.size() < 6) d.insert(d.begin(), '0');
    const int hh = (d[0] - '0') * 10 + (d[1] - '0');
    const int mm = (d[2] - '0') * 10 + (d[3] - '0');
    const int ss = (d[4] - '0') * 10 + (d[5] - '0');
    char buf[32];
    if (hh > 0) {
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", hh, mm, ss);
    } else {
        std::snprintf(buf, sizeof(buf), "%d:%02d", mm, ss);
    }
    return buf;
}

}  // namespace

int64_t TimerEngine::FocusLengthMs(FocusPhase phase) const {
    const int mins = (phase == FocusPhase::Work)        ? focusWorkMin_
                     : (phase == FocusPhase::ShortBreak) ? focusBreakMin_
                                                         : focusLongMin_;
    return static_cast<int64_t>(std::max(1, mins)) * 60000LL;
}

void TimerEngine::AdvanceFocus(bool keepRunning) {
    focusCompleted_ = false;
    if (focusPhase_ == FocusPhase::Work) {
        focusPhase_ = (focusRound_ >= 4) ? FocusPhase::LongBreak : FocusPhase::ShortBreak;
    } else if (focusPhase_ == FocusPhase::ShortBreak) {
        focusPhase_ = FocusPhase::Work;
        ++focusRound_;
    } else {
        focusPhase_ = FocusPhase::Work;
        focusRound_ = 1;
        focusCompleted_ = true;
    }

    totalMs_ = remainMs_ = FocusLengthMs(focusPhase_);
    if (focusCompleted_ || !keepRunning) {
        running_ = false;
        started_ = false;
    } else {
        running_ = true;
        started_ = true;
    }
}

void TimerEngine::SetMode(TimerMode m) {
    if (m == mode_) return;
    running_ = false;
    editing_ = false;
    digitBuf_.clear();
    alertActive_ = false;
    overtimeMs_ = 0;
    focusCompleted_ = false;

    if (mode_ == TimerMode::Timer) savedTimerMs_ = totalMs_;
    const TimerMode prev = mode_;
    mode_ = m;

    if (m == TimerMode::Focus) {
        focusPhase_ = FocusPhase::Work;
        focusRound_ = 1;
        started_ = false;
        totalMs_ = remainMs_ = FocusLengthMs(FocusPhase::Work);
    } else if (m == TimerMode::Stopwatch) {
        started_ = (elapsedMs_ > 0);
    } else if (prev == TimerMode::Focus || m == TimerMode::Timer) {
        started_ = false;
        totalMs_ = remainMs_ = savedTimerMs_;
    }
}

void TimerEngine::ConfigureFocus(int workMin, int shortMin, int longMin) {
    focusWorkMin_ = std::clamp(workMin, 1, 180);
    focusBreakMin_ = std::clamp(shortMin, 1, 60);
    focusLongMin_ = std::clamp(longMin, 1, 120);
    if (mode_ == TimerMode::Focus && !running_ && !started_) {
        totalMs_ = remainMs_ = FocusLengthMs(focusPhase_);
    }
}

void TimerEngine::SetPresetMinutes(int mins) {
    const int clamped = std::clamp(mins, 1, 1440);
    editing_ = false;
    digitBuf_.clear();
    alertActive_ = false;
    overtimeMs_ = 0;
    running_ = false;
    started_ = false;
    focusCompleted_ = false;
    mode_ = TimerMode::Timer;
    savedTimerMs_ = totalMs_ = remainMs_ = static_cast<int64_t>(clamped) * 60000LL;
}

void TimerEngine::StartDurationMs(int64_t ms) {
    constexpr int64_t kMinMs = 1000LL;
    constexpr int64_t kMaxMs = 24LL * 3600LL * 1000LL;
    const int64_t clamped = std::clamp(ms, kMinMs, kMaxMs);
    editing_ = false;
    digitBuf_.clear();
    alertActive_ = false;
    overtimeMs_ = 0;
    focusCompleted_ = false;
    mode_ = TimerMode::Timer;
    savedTimerMs_ = totalMs_ = remainMs_ = clamped;
    running_ = true;
    started_ = true;
}

void TimerEngine::AddMinute() {
    constexpr int64_t kOneMin = 60000LL;
    if (mode_ == TimerMode::Stopwatch) return;
    if (alertActive_) {
        alertActive_ = false;
        overtimeMs_ = 0;
        remainMs_ = kOneMin;
        totalMs_ = std::max(totalMs_, kOneMin);
        return;
    }
    remainMs_ += kOneMin;
    totalMs_ += kOneMin;
    if (mode_ == TimerMode::Timer) savedTimerMs_ = totalMs_;
}

void TimerEngine::ToggleRun() {
    if (alertActive_) {
        DismissAlert();
        return;
    }
    if (editing_) CommitDigitInput();
    focusCompleted_ = false;
    if (running_) {
        running_ = false;
    } else {
        if (mode_ != TimerMode::Stopwatch && remainMs_ <= 0) {
            remainMs_ = totalMs_;
        }
        running_ = true;
        started_ = true;
    }
}

void TimerEngine::Reset() {
    running_ = false;
    started_ = false;
    alertActive_ = false;
    overtimeMs_ = 0;
    editing_ = false;
    digitBuf_.clear();
    focusCompleted_ = false;
    if (mode_ == TimerMode::Stopwatch) {
        elapsedMs_ = 0;
    } else if (mode_ == TimerMode::Focus) {
        focusPhase_ = FocusPhase::Work;
        focusRound_ = 1;
        totalMs_ = remainMs_ = FocusLengthMs(FocusPhase::Work);
    } else {
        remainMs_ = totalMs_;
    }
}

void TimerEngine::DismissAlert() {
    alertActive_ = false;
    overtimeMs_ = 0;
    remainMs_ = totalMs_;
}

void TimerEngine::InputDigit(int d) {
    if (d < 0 || d > 9) return;
    if (!editing_) {
        editing_ = true;
        digitBuf_.clear();
    }
    if (digitBuf_.size() >= 6) return;
    if (digitBuf_.empty() && d == 0) return;
    digitBuf_.push_back(static_cast<char>('0' + d));
}

void TimerEngine::BackspaceDigit() {
    if (!editing_) return;
    if (!digitBuf_.empty()) {
        digitBuf_.pop_back();
    }
}

void TimerEngine::CommitDigitInput() {
    if (!editing_) return;
    std::string d = digitBuf_;
    editing_ = false;
    digitBuf_.clear();
    if (d.empty()) return;

    while (d.size() < 6) d.insert(d.begin(), '0');
    const int64_t hh = (d[0] - '0') * 10 + (d[1] - '0');
    const int64_t mm = (d[2] - '0') * 10 + (d[3] - '0');
    const int64_t ss = (d[4] - '0') * 10 + (d[5] - '0');
    const int64_t ms = ((hh * 60LL + mm) * 60LL + ss) * 1000LL;
    if (ms > 0) {
        mode_ = TimerMode::Timer;
        running_ = false;
        started_ = false;
        alertActive_ = false;
        overtimeMs_ = 0;
        savedTimerMs_ = totalMs_ = remainMs_ = ms;
    }
}

void TimerEngine::CancelDigitInput() {
    editing_ = false;
    digitBuf_.clear();
}

bool TimerEngine::Tick(int64_t deltaMs) {
    if (deltaMs <= 0) return false;

    if (alertActive_) {
        overtimeMs_ += deltaMs;
        if (overtimeMs_ > kAlertTimeoutMs) {
            DismissAlert();
        }
        return false;
    }

    if (!running_) return false;

    if (mode_ == TimerMode::Stopwatch) {
        elapsedMs_ += deltaMs;
        return false;
    }

    remainMs_ -= deltaMs;
    if (remainMs_ > 0) return false;

    if (mode_ == TimerMode::Timer) {
        const int64_t overshoot = -remainMs_;
        running_ = false;
        started_ = false;
        remainMs_ = 0;
        alertActive_ = true;
        overtimeMs_ = overshoot;
        return true;
    }

    // Focus mode: advance to the next block immediately.
    AdvanceFocus(true);
    return true;
}

TimerSnapshot TimerEngine::Snapshot() const {
    TimerSnapshot s;
    s.mode = mode_;
    s.focusPhase = focusPhase_;
    s.focusRound = focusRound_;
    s.running = running_;
    s.alertActive = alertActive_;
    s.totalMs = (mode_ == TimerMode::Stopwatch) ? 0 : totalMs_;
    s.overtimeMs = overtimeMs_;

    if (editing_) {
        s.displayMs = 0;
        s.progress = 0.f;
        s.formatted = FormatDigitBuf(digitBuf_.empty() ? "0" : digitBuf_);
        s.statusLabel = "Set timer";
        return s;
    }

    if (alertActive_) {
        s.displayMs = overtimeMs_;
        s.progress = 1.f;
        s.formatted = FormatCountdown(overtimeMs_, true);
        s.statusLabel = "Time's up";
        return s;
    }

    if (mode_ == TimerMode::Stopwatch) {
        s.displayMs = elapsedMs_;
        s.progress = 0.f;
        s.formatted = FormatStopwatch(elapsedMs_);
        s.statusLabel = running_ ? "Stopwatch" : (elapsedMs_ > 0 ? "Paused" : "Stopwatch");
        return s;
    }

    s.displayMs = remainMs_;
    if (totalMs_ > 0) {
        const double done = static_cast<double>(totalMs_ - remainMs_) / static_cast<double>(totalMs_);
        s.progress = static_cast<float>(std::clamp(done, 0.0, 1.0));
    } else {
        s.progress = 0.f;
    }
    s.formatted = FormatCountdown(remainMs_, false);

    if (mode_ == TimerMode::Timer) {
        s.statusLabel = running_ ? "Timer" : (started_ ? "Paused" : "Timer");
    } else if (focusCompleted_) {
        s.statusLabel = "Session complete";
    } else if (focusPhase_ == FocusPhase::Work) {
        s.statusLabel = "Focus \xC2\xB7 Round " + std::to_string(focusRound_);
    } else if (focusPhase_ == FocusPhase::ShortBreak) {
        s.statusLabel = "Short Break";
    } else {
        s.statusLabel = "Long Break";
    }
    return s;
}

bool TimerEngine::HasActiveIndicator() const {
    return running_ || started_ || alertActive_;
}

bool TimerEngine::IsFocusQuiet() const {
    return mode_ == TimerMode::Focus && running_ && focusPhase_ == FocusPhase::Work && !alertActive_;
}

}  // namespace mydock::linux_app
