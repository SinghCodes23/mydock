#pragma once

namespace mydock::linux_app {

inline constexpr float kExpandK = 510.f;
inline constexpr float kExpandC = 55.f;
inline constexpr float kCollapseK = 520.f;
inline constexpr float kCollapseC = 46.f;
inline constexpr float kSlideK = 370.f;
inline constexpr float kSlideC = 38.f;
inline constexpr float kTileK = 200.f;
inline constexpr float kTileC = 16.f;

struct Spring {
    float pos = 0.f;
    float vel = 0.f;
    float target = 0.f;
    float k = kExpandK;
    float c = kExpandC;

    static constexpr float kEps = 0.0007f;
    static constexpr float kEpsV = 0.0007f;

    void Snap(float v);
    bool Settled() const;
    // Advances by dt seconds using semi-implicit Euler substepping.
    // Returns true while still moving; snaps cleanly and returns false once settled.
    bool Step(float dt);
};

}  // namespace mydock::linux_app
