// How much bullet time is left, and whether it is on.
#pragma once

#include <algorithm>

namespace BulletTime {

struct Meter {
    // The least charge it can be turned on with, so a key held at empty does not flicker.
    static constexpr float kLeast = 0.1f;
    // Refilling takes this many times as long as using it up.
    static constexpr float kRefill = 2.0f;

    float charge = 1.0f;
    bool active = false;

    // `seconds` of real time, whether the key went down, and the seconds a full charge lasts.
    void Tick(float seconds, bool pressed, float duration) {
        if (pressed) {
            active = !active && charge >= kLeast;
        }
        if (active) {
            charge = (std::max)(charge - seconds / duration, 0.0f);
            active = charge > 0.0f;
        } else {
            charge = (std::min)(charge + seconds / (duration * kRefill), 1.0f);
        }
    }
};

}
