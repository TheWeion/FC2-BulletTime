#include "clock.h"

#include "engine.h"

#include <cmath>
#include <cstdint>

namespace {
    using BulletTime::Field;

    // The game's one CTimer: the frame's seconds times the scale, the frame's real seconds, a byte set
    // while the game is paused, and the scale, which only the constructor writes. All but the byte are
    // doubles.
    FCSE::Relocation<uint8_t**> g_timer{FCSE::Uplay(0x01606360)};
    constexpr ptrdiff_t kFrameSeconds = 0x38;
    constexpr ptrdiff_t kRealFrameSeconds = 0x40;
    constexpr ptrdiff_t kPaused = 0x48;
    constexpr ptrdiff_t kScale = 0x50;

    // The physics system, its world, and the world's step in seconds, a float.
    FCSE::Relocation<uint8_t**> g_physics{FCSE::Uplay(0x01613D60)};
    constexpr ptrdiff_t kPhysicsWorld = 0x90;
    constexpr ptrdiff_t kStep = 0x198;
    constexpr float kOwnStep = 1.0f / 60.0f;

    // CPawnInputListener::UpdateLook: turns the look by the mouse's axes times the frame's seconds.
    using UpdateLookFn = void(__fastcall*)(uint8_t* listener, void* unused);
    FCSE::Relocation<UpdateLookFn> g_updateLook{FCSE::Uplay(0x00143C40)};
    UpdateLookFn g_originalUpdateLook = nullptr;

    float g_speed = 1.0f;
    // The physics world whose step is slowed, or null.
    uint8_t* g_slowed = nullptr;

    uint8_t* Timer() { return g_timer ? *g_timer.get() : nullptr; }

    void __fastcall UpdateLookDetour(uint8_t* listener, void* unused) {
        uint8_t* timer = Timer();
        if (g_speed == 1.0f || timer == nullptr) {
            g_originalUpdateLook(listener, unused);
            return;
        }
        double& seconds = Field<double>(timer, kFrameSeconds);
        const double scaled = seconds;
        seconds = Field<double>(timer, kRealFrameSeconds);
        g_originalUpdateLook(listener, unused);
        seconds = scaled;
    }

    // Physics moves in whole steps of a 60th of a game second, which slowed down would be a visible
    // stutter, so the step shrinks with the speed and there are as many a real second as ever.
    void SetStep(float speed) {
        uint8_t* system = g_physics ? *g_physics.get() : nullptr;
        uint8_t* world = system != nullptr ? Field<uint8_t*>(system, kPhysicsWorld) : nullptr;
        if (world == nullptr) {
            g_slowed = nullptr;
            return;
        }
        float& step = Field<float>(world, kStep);
        // A step that is neither the engine's nor ours is not a step on this build.
        if (world != g_slowed && std::fabs(step - kOwnStep) > 1e-6f) {
            return;
        }
        step = kOwnStep * speed;
        g_slowed = speed == 1.0f ? nullptr : world;
    }
}

bool BulletTime::Clock::Install() {
    if (!g_timer) {
        FCSE::Logf("clock: the game's clock was not found in this build, so there is no bullet time");
        return false;
    }
    if (!Hook(g_updateLook, &UpdateLookDetour, &g_originalUpdateLook)) {
        FCSE::Logf("clock: the look cannot be hooked, so the mouse is slowed with the game");
    }
    return true;
}

void BulletTime::Clock::SetSpeed(float speed) {
    uint8_t* timer = Timer();
    // Left alone at the game's own speed, so another plugin can set the scale then.
    if (timer == nullptr || (speed == 1.0f && g_speed == 1.0f)) {
        return;
    }
    Field<double>(timer, kScale) = speed;
    SetStep(speed);
    g_speed = speed;
}

bool BulletTime::Clock::Paused() {
    const uint8_t* timer = Timer();
    return timer == nullptr || Field<uint8_t>(timer, kPaused) != 0;
}
