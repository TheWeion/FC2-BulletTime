#include "player.h"

#include "animation.h"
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
    // And where it comes to that entity's next task, whose place in the entity's list is in EDI.
    FCSE::Relocation<uint8_t*> g_nextTask{FCSE::Pattern("8B 47 04 8B 16 0F 18 08 8B 42 04 8B CE FF D0 84 C0 75 27")};
    // An entity's lists of tasks, one a step, each ended by a null. What it carries is in them too: each
    // entity's own task, a part of the entity, comes before its components' and those of what it carries.
    constexpr ptrdiff_t kTasks = 0xAC;
    constexpr ptrdiff_t kTasksSize = 0x0C;
    constexpr ptrdiff_t kOwnTask = 0x04;
    // The outermost entity it is carried by, itself if none; and what it carries, an array of proxies.
    constexpr ptrdiff_t kOutermost = 0xC8;
    constexpr ptrdiff_t kHierarchy = 0x78;
    constexpr ptrdiff_t kCarried = 0x2C;
    constexpr ptrdiff_t kCarriedCount = 0x30;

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
    bool g_updating = false;
    const uint8_t* g_player = nullptr;
    uint32_t g_step = 0;
    // The player's part of the list of what they ride in, while that is updated.
    const uint8_t* const* g_tasksBegin = nullptr;
    const uint8_t* const* g_tasksEnd = nullptr;
    // The rate the wanted velocity is at, and whose it is.
    float g_velocityRate = 1.0f;
    const uint8_t* g_velocityPawn = nullptr;

    void __fastcall UpdateEntitiesDetour(void* system, void* unused, float seconds, uint32_t step) {
        g_seconds = seconds;
        g_step = step;
        g_player = BulletTime::Player::Entity();
        g_originalUpdateEntities(system, unused, seconds, step);
        g_player = nullptr;
        g_tasksBegin = g_tasksEnd = nullptr;
        g_updating = false;
        BulletTime::Animation::SetPlayers(false);
    }

    void SetUpdating(FCSE_MidHookContext* ctx, bool updating) {
        g_updating = updating;
        *reinterpret_cast<float*>(ctx->esp + kSecondsArgument) = updating ? g_seconds * g_rate : g_seconds;
        BulletTime::Animation::SetPlayers(updating);
    }

    bool Carries(const uint8_t* entity, const uint8_t* other) {
        if (entity == other) {
            return true;
        }
        const uint8_t* hierarchy = entity != nullptr ? Field<const uint8_t*>(entity, kHierarchy) : nullptr;
        const uint32_t count = hierarchy != nullptr ? Field<uint32_t>(hierarchy, kCarriedCount) : 0;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* proxy = Field<const uint8_t* const*>(hierarchy, kCarried)[i];
            if (proxy != nullptr && Carries(Field<const uint8_t*>(proxy, kProxyEntity), other)) {
                return true;
            }
        }
        return false;
    }

    // At the wheel the player's tasks are in the car's list: they get the player's time, the car the world's.
    void FindTasks(const uint8_t* outermost) {
        const uint8_t* const* task = Field<const uint8_t* const*>(outermost, kTasks + g_step * kTasksSize);
        while (task != nullptr && *task != nullptr && *task != g_player + kOwnTask) {
            ++task;
        }
        if (task == nullptr || *task == nullptr) {
            return;
        }
        g_tasksBegin = task;
        const void* entityTask = Field<const void*>(*task, 0);
        while (*task != nullptr && (Field<const void*>(*task, 0) != entityTask || Carries(g_player, *task - kOwnTask))) {
            ++task;
        }
        g_tasksEnd = task;
    }

    void OnNextEntity(FCSE_MidHookContext* ctx) {
        if (g_player != nullptr) {
            const uint8_t* entity = *reinterpret_cast<const uint8_t* const*>(ctx->ebx);
            g_tasksBegin = g_tasksEnd = nullptr;
            if (entity != g_player && entity == Field<const uint8_t*>(g_player, kOutermost)) {
                FindTasks(entity);
            }
            SetUpdating(ctx, entity == g_player);
        }
    }

    // The loop leaves a list for a job and comes back partway, so each task is told by its place.
    void OnNextTask(FCSE_MidHookContext* ctx) {
        if (g_tasksBegin != nullptr) {
            const auto* task = reinterpret_cast<const uint8_t* const*>(ctx->edi);
            SetUpdating(ctx, task >= g_tasksBegin && task < g_tasksEnd);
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
    if (!g_nextTask || !FCSE::ApiPointer()->MidHook(g_nextTask.get(), &OnNextTask)) {
        FCSE::Logf("player: an entity's tasks were not found, so the player is as slow as everyone in a vehicle");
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

float BulletTime::Player::ExtraSeconds() { return g_updating ? g_seconds * (g_rate - 1.0f) : 0.0f; }
