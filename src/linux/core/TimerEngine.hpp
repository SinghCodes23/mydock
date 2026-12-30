#pragma once

#include <cstdint>
#include <string>

namespace mydock::linux_app {

enum class TimerMode { Timer = 0, Stopwatch = 1, Focus = 2 };
enum class FocusPhase { Work, ShortBreak, LongBreak };

struct TimerSnapshot {
    TimerMode mode = TimerMode::Timer;
    FocusPhase focusPhase = FocusPhase::Work;
    int focusRound = 1;
    bool running = false;
    bool alertActive = false;
    int64_t displayMs = 0;
    int64_t totalMs = 0;
    int64_t overtimeMs = 0;
    float progress = 0.f;
    std::string formatted;
    std::string statusLabel;
};

class TimerEngine {
public:
    void SetMode(TimerMode m);
    void ConfigureFocus(int workMin, int shortMin, int longMin);
    void SetPresetMinutes(int mins);
    void StartDurationMs(int64_t ms);
    void AddMinute();
    void ToggleRun();
    void Reset();
    void DismissAlert();
    void InputDigit(int d);
    void BackspaceDigit();
    void CommitDigitInput();
    void CancelDigitInput();
    bool IsEditing() const { return editing_; }
    // Advances timers by deltaMs. Returns true if an alert or focus phase transition just triggered.
    bool Tick(int64_t deltaMs);
    TimerSnapshot Snapshot() const;
    bool HasActiveIndicator() const;
    bool IsFocusQuiet() const;

private:
    int64_t FocusLengthMs(FocusPhase phase) const;
    void AdvanceFocus(bool keepRunning);

    TimerMode mode_ = TimerMode::Timer;
    FocusPhase focusPhase_ = FocusPhase::Work;
    int focusRound_ = 1;
    int focusWorkMin_ = 25;
    int focusBreakMin_ = 5;
    int focusLongMin_ = 15;
    bool focusCompleted_ = false;

    bool running_ = false;
    bool started_ = false;
    bool alertActive_ = false;

    int64_t savedTimerMs_ = 10LL * 60000LL;
    int64_t totalMs_ = 10LL * 60000LL;
    int64_t remainMs_ = 10LL * 60000LL;
    int64_t elapsedMs_ = 0;
    int64_t overtimeMs_ = 0;

    bool editing_ = false;
    std::string digitBuf_;
};

}  // namespace mydock::linux_app
