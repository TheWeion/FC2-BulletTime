#include "hud.h"

#include "engine.h"

namespace {
    // The engine's registry, whose slot holds the main HUD's second base while there is one.
    FCSE::Relocation<uint8_t**> g_registry{FCSE::Uplay(0x016454D0)};
    constexpr ptrdiff_t kHudSlot = 0x08;
    constexpr ptrdiff_t kHudBase = 0x74;
    // In CFCXMainHudUI: seconds until the health bar hides.
    constexpr ptrdiff_t kHealthCountdown = 0x298;
}

bool BulletTime::Hud::Shown() {
    const uint8_t* registry = g_registry ? *g_registry.get() : nullptr;
    const uint8_t* slot = registry != nullptr ? Field<const uint8_t*>(registry, kHudSlot) : nullptr;
    return slot != nullptr && Field<float>(slot, kHealthCountdown - kHudBase) > 0.0f;
}
