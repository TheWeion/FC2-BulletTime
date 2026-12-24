#include "player.h"

#include "engine.h"

#include <initializer_list>

namespace {
    using BulletTime::Field;

    // The local player's terminal; its implementation, which holds the proxy of the player's entity; and
    // the entity in the proxy.
    using GetTerminalFn = uint8_t*(__cdecl*)();
    FCSE::Relocation<GetTerminalFn> g_getTerminal{FCSE::Uplay(0x00831870)};
    constexpr ptrdiff_t kImplementation = 0x04;
    constexpr ptrdiff_t kPlayerProxy = 0x08;
    constexpr ptrdiff_t kProxyEntity = 0x0C;

    // CEntitySystem::Update, run before and after the physics: hands every entity's components, those of
    // what it carries included, the frame's seconds.
    using UpdateEntitiesFn = void(__fastcall*)(void* system, void* unused, float seconds, uint32_t step);
    FCSE::Relocation<UpdateEntitiesFn> g_updateEntities{FCSE::Uplay(0x004E7480)};
    UpdateEntitiesFn g_originalUpdateEntities = nullptr;
    // In it, where its loop comes to the next entity, whose place in the list is in EBX. The seconds it
    // passes on are read from its own argument each time, this far up the stack.
    FCSE::Relocation<uint8_t*> g_nextEntity{
        FCSE::Pattern("8B 7B 04 8B 37 3B F5 0F 84 ?? ?? ?? ?? 8B 47 04 8B 16 0F 18 08")};
    constexpr ptrdiff_t kSecondsArgument = 0x45C;

    // CPawnInputListener::UpdateSpeed: eases the velocity the player wants, which the physics moves them at
    // in the game's time. The listener's pawn, the pawn's data, and the velocity in it.
    using UpdateSpeedFn = void(__fastcall*)(uint8_t* listener, void* unused);
    FCSE::Relocation<UpdateSpeedFn> g_updateSpeed{FCSE::Uplay(0x00143DE0)};
    UpdateSpeedFn g_originalUpdateSpeed = nullptr;
    constexpr ptrdiff_t kListenerPawn = 0x20;
    constexpr ptrdiff_t kPawnData = 0x10;
    constexpr ptrdiff_t kWantedVelocity = 0x140 + 0xB0;

    // Where the pawn's animation is told how fast it goes, in first person and out of it, which picks walking
    // or sprinting. The beautifier's pawn, and the velocity it reads, a copy of the wanted one.
    using AnimatePawnFn = void(__fastcall*)(uint8_t* beautifier, void* unused, float seconds);
    FCSE::Relocation<AnimatePawnFn> g_animateFirst{FCSE::Uplay(0x0009F2B0)};
    FCSE::Relocation<AnimatePawnFn> g_animateThird{FCSE::Uplay(0x000AC190)};
    AnimatePawnFn g_originalAnimateFirst = nullptr;
    AnimatePawnFn g_originalAnimateThird = nullptr;
    constexpr ptrdiff_t kBeautifierPawn = 0x10;
    constexpr ptrdiff_t kVelocity = 0x2D0 + 0xB0;

    float g_rate = 1.0f;
    float g_seconds = 0.0f;
    float g_extra = 0.0f;
    bool g_updating = false;
    const uint8_t* g_player = nullptr;
    // The rate the wanted velocity is at, and whose it is.
    float g_velocityRate = 1.0f;
    const uint8_t* g_velocityPawn = nullptr;

    void __fastcall UpdateEntitiesDetour(void* system, void* unused, float seconds, uint32_t step) {
        g_seconds = seconds;
        g_player = BulletTime::Player::Entity();
        g_originalUpdateEntities(system, unused, seconds, step);
        g_player = nullptr;
        g_extra = 0.0f;
        g_updating = false;
    }

    // At the wheel the player is one of the car's own children, so the car keeps the world's time.
    void OnNextEntity(FCSE_MidHookContext* ctx) {
        if (g_player != nullptr) {
            g_updating = *reinterpret_cast<const uint8_t* const*>(ctx->ebx) == g_player;
            g_extra = g_updating ? g_seconds * (g_rate - 1.0f) : 0.0f;
            *reinterpret_cast<float*>(ctx->esp + kSecondsArgument) = g_seconds + g_extra;
        }
    }

    // The engine eases from the velocity it left, so it is given that back at its own scale.
    void __fastcall UpdateSpeedDetour(uint8_t* listener, void* unused) {
        const uint8_t* pawn = Field<const uint8_t*>(listener, kListenerPawn);
        const uint8_t* data = pawn != nullptr ? Field<const uint8_t*>(pawn, kPawnData) : nullptr;
        if (data == nullptr || (g_rate == 1.0f && g_velocityRate == 1.0f)) {
            g_originalUpdateSpeed(listener, unused);
            return;
        }
        float(&velocity)[3] = Field<float[3]>(data, kWantedVelocity);
        for (float& axis : velocity) {
            axis /= g_velocityRate;
        }
        g_originalUpdateSpeed(listener, unused);
        g_velocityRate = g_rate;
        g_velocityPawn = pawn;
        for (float& axis : velocity) {
            axis *= g_velocityRate;
        }
    }

    // A walk hurried past the world's time would be animated as a sprint, so the animation sees it unhurried.
    template <AnimatePawnFn& Original>
    void __fastcall AnimatePawnDetour(uint8_t* beautifier, void* unused, float seconds) {
        const uint8_t* pawn = Field<const uint8_t*>(beautifier, kBeautifierPawn);
        if (g_velocityRate == 1.0f || pawn == nullptr || pawn != g_velocityPawn) {
            Original(beautifier, unused, seconds);
            return;
        }
        float(&velocity)[3] = Field<float[3]>(Field<const uint8_t*>(pawn, kPawnData), kVelocity);
        const float hurried[3] = {velocity[0], velocity[1], velocity[2]};
        for (float& axis : velocity) {
            axis /= g_velocityRate;
        }
        Original(beautifier, unused, seconds);
        for (int axis = 0; axis < 3; ++axis) {
            velocity[axis] = hurried[axis];
        }
    }
}

bool BulletTime::Player::Install() {
    if (!g_nextEntity || !Hook(g_updateEntities, &UpdateEntitiesDetour, &g_originalUpdateEntities) ||
        !FCSE::ApiPointer()->MidHook(g_nextEntity.get(), &OnNextEntity)) {
        FCSE::Logf("player: how entities are updated was not found, so the player is slowed as much as everyone");
        return false;
    }
    if (!Hook(g_updateSpeed, &UpdateSpeedDetour, &g_originalUpdateSpeed)) {
        FCSE::Logf("player: the player's speed cannot be hooked, so they walk as slowly as everyone");
    }
    if (!Hook(g_animateFirst, &AnimatePawnDetour<g_originalAnimateFirst>, &g_originalAnimateFirst) ||
        !Hook(g_animateThird, &AnimatePawnDetour<g_originalAnimateThird>, &g_originalAnimateThird)) {
        FCSE::Logf("player: the walking animation cannot be hooked, so walking can look like sprinting");
    }
    return true;
}

const uint8_t* BulletTime::Player::Entity() {
    const uint8_t* at = g_getTerminal ? g_getTerminal() : nullptr;
    for (const ptrdiff_t offset : {kImplementation, kPlayerProxy, kProxyEntity}) {
        at = at != nullptr ? Field<const uint8_t*>(at, offset) : nullptr;
    }
    return at;
}

void BulletTime::Player::SetRate(float rate) { g_rate = rate; }

float BulletTime::Player::Rate() { return g_rate; }

bool BulletTime::Player::Updating() { return g_updating; }

float BulletTime::Player::ExtraSeconds() { return g_extra; }
