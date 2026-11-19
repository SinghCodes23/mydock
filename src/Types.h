#pragma once
// Small shared value types used by the guard, the notch window and later phases.

namespace mydock {

enum class ContextMode {
    Normal,               // pill behaves normally
    BrowserClickThrough,  // browser focused: pill dimmed + click-through while minimized
    FullscreenVideo,      // fullscreen browser / media player: pill unobtrusive, top strip armed
    Dormant               // fullscreen game: window hidden, strip disabled, memory trimmed
};

struct GuardState {
    ContextMode mode = ContextMode::Normal;
    bool dnd = false;  // Focus Assist / presentation / busy / dormant: silence popups

    bool operator==(const GuardState& o) const { return mode == o.mode && dnd == o.dnd; }
    bool operator!=(const GuardState& o) const { return !(*this == o); }
};

enum class MicState { None, Active, Muted };  // None = no app using the mic

}  // namespace mydock
