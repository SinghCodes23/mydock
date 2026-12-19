#include "core/Spring.hpp"

#include <algorithm>
#include <cmath>

namespace mydock::linux_app {

void Spring::Snap(float v) {
    pos = v;
    target = v;
    vel = 0.f;
}

bool Spring::Settled() const {
    return pos == target && vel == 0.f;
}

bool Spring::Step(float dt) {
    if (Settled()) return false;
    if (dt <= 0.f) return true;

    dt = std::min(dt, 0.1f);
    constexpr float kMaxSubstep = 1.f / 240.f;
    const int steps = std::max(1, static_cast<int>(std::ceil(dt / kMaxSubstep)));
    const float h = dt / static_cast<float>(steps);

    for (int i = 0; i < steps; ++i) {
        const float accel = -k * (pos - target) - c * vel;
        vel += accel * h;
        pos += vel * h;
    }

    if (std::fabs(pos - target) < kEps && std::fabs(vel) < kEpsV) {
        Snap(target);
        return false;
    }
    return true;
}

}  // namespace mydock::linux_app
