#include "animation.h"

#include "engine.h"
#include "player.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace {
    using BulletTime::Field;
    using Word = uint32_t;

    // The animation system's context, which holds the clock: a float of seconds, moved on once a frame.
    FCSE::Relocation<uint8_t**> g_context{FCSE::Uplay(0x01605630)};
    constexpr ptrdiff_t kClock = 0x10;

    // How far the player's clock is ahead of the world's. One for all they are made of and carry, as clips are
    // started on several at once, and a gun may be new, or go without updates while it is put away. It is
    // never given up, or their clips, which are timed from when they started, would jump as bullet time ends.
    float g_lead = 0.0f;
    // The world's clock as of the last time that grew.
    float g_grown = -1.0f;
    // Whether the components' own code is hooked, without which nothing may be told another time.
    bool g_installed = false;

    // The components that have been the player's. One that no longer is, as a gun dropped, keeps the lead it
    // left with, for its clips' sake; so does whatever is made where one was, which only ever sees it steady.
    struct Lead {
        bool player = false;
        float left = 0.0f;
        // Put in the player's hands by an animation, as a syringe is, and theirs even if not updated with them.
        bool handed = false;
        float Seconds() const { return player ? g_lead : left; }
    };
    // The game thread's, as every reader of the clock is: the jobs are handed the time.
    std::unordered_map<const void*, Lead> g_leads;

    // While alive, the clock is `component`'s own.
    class OwnClock {
    public:
        explicit OwnClock(const void* component) {
            const auto lead = g_leads.find(component);
            uint8_t* context = *g_context.get();
            // One without a lead has the world's clock, which is in place unless this is within the player's.
            if (context == nullptr || (lead == g_leads.end() && g_world == nullptr)) {
                return;
            }
            m_clock = &Field<float>(context, kClock);
            m_was = *m_clock;
            // Against the world's, which one component's code calling another's has already changed.
            m_worldWas = g_world;
            g_world = m_worldWas != nullptr ? m_worldWas : &m_was;
            *m_clock = *g_world + (lead != g_leads.end() ? lead->second.Seconds() : 0.0f);
        }
        ~OwnClock() {
            if (m_clock != nullptr) {
                *m_clock = m_was;
                g_world = m_worldWas;
            }
        }
        OwnClock(const OwnClock&) = delete;
        OwnClock& operator=(const OwnClock&) = delete;

        static float World(const uint8_t* context) { return g_world != nullptr ? *g_world : Field<float>(context, kClock); }

        // The same for the whole of the player's update.
        static void SetPlayers(bool updating) {
            uint8_t* context = *g_context.get();
            if (updating == g_players || context == nullptr) {
                return;
            }
            g_players = updating;
            float& clock = Field<float>(context, kClock);
            if (updating) {
                g_playersWorld = clock;
                g_world = &g_playersWorld;
                clock += g_lead;
            } else {
                clock = g_playersWorld;
                g_world = nullptr;
            }
        }

    private:
        static inline bool g_players = false;
        static inline float g_playersWorld = 0.0f;
        static inline const float* g_world = nullptr;
        float* m_clock = nullptr;
        float m_was = 0.0f;
        const float* m_worldWas = nullptr;
    };

    // Once a frame, how far ahead the player's is.
    void Grow() {
        const uint8_t* context = *g_context.get();
        const float extra = BulletTime::Player::ExtraSeconds();
        if (extra > 0.0f && context != nullptr && g_grown != OwnClock::World(context)) {
            g_grown = OwnClock::World(context);
            g_lead += extra;
        }
    }

    // Before anything in the component asks the time: whose clock it goes by.
    void Follow(const void* component) {
        if (!BulletTime::Player::Updating()) {
            const auto lead = g_leads.find(component);
            if (lead != g_leads.end() && lead->second.player && !lead->second.handed) {
                lead->second = {false, g_lead};
            }
            return;
        }
        g_leads[component].player = true;
    }

    // The steps an animation component is updated in, each run at once or as a job, whose start gathers what
    // the job needs, the time included. Both are given the step, or the task inside it, and lead to the
    // component.
    using StepFn = void(__fastcall*)(uint8_t* step, void* unused, float seconds, uint32_t mask);
    FCSE::Relocation<StepFn> g_run{
        FCSE::Pattern("D9 44 24 04 8B C1 8B 4C 24 08 8B 50 10 51 51 8B 48 30 D9 1C 24 03 48 14 FF D2 C2 08 00")};
    FCSE::Relocation<StepFn> g_start{
        FCSE::Pattern("56 8B F1 57 8D 7E 04 8B CF E8 ?? ?? ?? ?? D9 44 24 0C 8B 44 24 10 8B 96 B0 00 00 00 50 51 8B "
                      "8E C0 00 00 00 D9 1C 24 03 8E B4 00 00 00 57 FF D2 5F 5E C2 08 00")};
    StepFn g_originalRun = nullptr;
    StepFn g_originalStart = nullptr;
    constexpr ptrdiff_t kTaskComponent = 0x30;
    constexpr ptrdiff_t kStepComponent = 0xC0;
    // The same two for the component that lays a held weapon's pose over the arms, which times its changes of
    // pose by the clock too: on the world's they would trail the arms, and the sights with them.
    FCSE::Relocation<StepFn> g_runPose{
        FCSE::Pattern("D9 44 24 04 8B C1 8B 4C 24 08 8B 50 10 51 51 8B 48 28 D9 1C 24 03 48 14 FF D2 C2 08 00")};
    FCSE::Relocation<StepFn> g_startPose{
        FCSE::Pattern("56 8B F1 57 8D 7E 04 8B CF E8 ?? ?? ?? ?? D9 44 24 0C 8B 44 24 10 8B 96 A8 00 00 00 50 51 8B "
                      "8E B8 00 00 00")};
    StepFn g_originalRunPose = nullptr;
    StepFn g_originalStartPose = nullptr;
    constexpr ptrdiff_t kPoseTaskComponent = 0x28;
    constexpr ptrdiff_t kPoseStepComponent = 0xB8;

    template <ptrdiff_t Component, StepFn& Original>
    void __fastcall StepDetour(uint8_t* step, void* unused, float seconds, uint32_t mask) {
        const void* component = Field<const void*>(step, Component);
        Follow(component);
        const OwnClock clock(component);
        Original(step, unused, seconds, mask);
    }

    // The component's functions through which the rest of the game asks for a clip or for where one is, all
    // __thiscall and the full component's. A clip started by the world's
    // clock would be under way before it began.
    template <uint32_t Rva, class... Arguments>
    struct Entry {
        using Fn = uint32_t(__fastcall*)(void* component, void* unused, Arguments... arguments);
        static inline Fn original = nullptr;
        static uint32_t __fastcall Detour(void* component, void* unused, Arguments... arguments) {
            const OwnClock clock(component);
            return original(component, unused, arguments...);
        }
        static bool Install() {
            return BulletTime::Hook(FCSE::Relocation<Fn>{FCSE::Uplay(Rva)}, &Detour, &original);
        }
    };

    // Puts one of a pawn's items in its hand, in the middle of an animation, and starts the item's own clip.
    // Nothing else says yet that the item is the player's, so its clip would start by the world's clock and
    // skip ahead by the whole lead once it is seen to be theirs.
    using HandItemFn = void(__cdecl*)(const uint8_t* pawn, void* item, void* bone, void* clip, void* at);
    FCSE::Relocation<HandItemFn> g_handItem{FCSE::Uplay(0x0013B5B0)};
    HandItemFn g_originalHandItem = nullptr;
    constexpr ptrdiff_t kPawnProxy = 0x08;
    constexpr ptrdiff_t kProxyEntity = 0x0C;
    bool g_handing = false;

    void __cdecl HandItemDetour(const uint8_t* pawn, void* item, void* bone, void* clip, void* at) {
        const uint8_t* proxy = pawn != nullptr ? Field<const uint8_t*>(pawn, kPawnProxy) : nullptr;
        const uint8_t* player = BulletTime::Player::Entity();
        g_handing = proxy != nullptr && player != nullptr && Field<const uint8_t*>(proxy, kProxyEntity) == player;
        g_originalHandItem(pawn, item, bone, clip, at);
        g_handing = false;
    }

    // The simple component's start of a clip, the one an item is given.
    using PlayFn = uint32_t(__fastcall*)(void* component, void* unused, Word clip, Word loop);
    PlayFn g_originalPlay = nullptr;
    uint32_t __fastcall PlayDetour(void* component, void* unused, Word clip, Word loop) {
        if (g_handing) {
            g_leads[component] = {true, 0.0f, true};
        } else if (const auto lead = g_leads.find(component); lead != g_leads.end() && lead->second.handed) {
            // Someone else's now, or something made where the item was.
            lead->second = {false, g_lead};
        }
        const OwnClock clock(component);
        return g_originalPlay(component, unused, clip, loop);
    }

    // Has something with a simple component, attached to a full one, play its part of a clip that one plays: a
    // door or a car's, with the arms that open it. The part starts by the clock of those arms but is stepped in
    // its own update, so it goes by theirs too. Who it is attached to does not tell whose: a guard's door is
    // attached to the player it is opened for as well.
    using DriveFn = void(__fastcall*)(void* simple, void* unused, const uint8_t* driver, Word clip, Word other);
    FCSE::Relocation<DriveFn> g_drive{FCSE::Uplay(0x00517160)};
    DriveFn g_originalDrive = nullptr;
    // The other way it is asked to: by a moment in the arms' own clip, as most doors are.
    using CueFn = void(__fastcall*)(void* simple, void* unused, const uint8_t* driver, Word clip);
    FCSE::Relocation<CueFn> g_cue{
        FCSE::Pattern("83 EC 58 53 55 56 57 6A 00 68 80 00 00 00 89 4C 24 18 E8 ?? ?? ?? ?? 83 C4 08 85 C0 74")};
    CueFn g_originalCue = nullptr;
    // An entity's component of a class, here CAnimationComponent's.
    using ComponentFn = const void*(__fastcall*)(const uint8_t* entity, void* unused, const void* type);
    FCSE::Relocation<ComponentFn> g_component{FCSE::Uplay(0x004E2CC0)};
    FCSE::Relocation<const void*> g_full{FCSE::Uplay(0x00FDF190)};

    // Before the engine's own code, which lets go of the driver's proxy.
    void GoBy(const void* simple, const uint8_t* driver) {
        const uint8_t* entity = driver != nullptr ? Field<const uint8_t*>(driver, kProxyEntity) : nullptr;
        const void* component = entity != nullptr ? g_component(entity, nullptr, g_full.get()) : nullptr;
        if (component != nullptr) {
            const auto lead = g_leads.find(component);
            const auto own = g_leads.find(simple);
            if (lead == g_leads.end()) {
                g_leads.erase(simple);
            } else if (own == g_leads.end() || !own->second.player || !lead->second.player) {
                // Not one that is the player's already, as their gun, which stops being so once dropped.
                g_leads[simple] = {lead->second.player, lead->second.left, lead->second.player};
            }
        }
    }

    void __fastcall DriveDetour(void* simple, void* unused, const uint8_t* driver, Word clip, Word other) {
        GoBy(simple, driver);
        const OwnClock clock(simple);
        g_originalDrive(simple, unused, driver, clip, other);
    }

    void __fastcall CueDetour(void* simple, void* unused, const uint8_t* driver, Word clip) {
        GoBy(simple, driver);
        const OwnClock clock(simple);
        g_originalCue(simple, unused, driver, clip);
    }

    // Starts a clip on two components at once, a gun and the arms that draw it, both timed by the first's
    // clock, so from here on they go by the same one: the player's if either does, or the one further ahead.
    using PairFn = uint32_t(__fastcall*)(void* component, void* unused, Word clip, void* partner, Word a, Word b);
    PairFn g_originalPair = nullptr;
    uint32_t __fastcall PairDetour(void* component, void* unused, Word clip, void* partner, Word a, Word b) {
        const auto one = g_leads.find(component);
        const auto other = g_leads.find(partner);
        if (one != g_leads.end() || other != g_leads.end()) {
            const Lead first = one != g_leads.end() ? one->second : Lead{};
            const Lead second = other != g_leads.end() ? other->second : Lead{};
            const Lead ahead = {first.player || second.player, (std::max)(first.left, second.left)};
            g_leads[component] = ahead;
            g_leads[partner] = ahead;
        }
        const OwnClock clock(component);
        return g_originalPair(component, unused, clip, partner, a, b);
    }
}

void BulletTime::Animation::SetPlayers(bool updating) {
    if (!g_installed) {
        return;
    }
    if (updating) {
        Grow();
    }
    OwnClock::SetPlayers(updating);
}

bool BulletTime::Animation::Install() {
    // The steps last: until they are in, no component has a clock of its own.
    if (!g_context || !g_run || !g_start ||
        !Hook(FCSE::Relocation<PlayFn>{FCSE::Uplay(0x005178E0)}, &PlayDetour, &g_originalPlay) ||
        !Entry<0x0051F3A0, Word, Word, Word>::Install() || !Entry<0x0051F920, Word, Word, Word, Word>::Install() ||
        !Hook(FCSE::Relocation<PairFn>{FCSE::Uplay(0x00521EB0)}, &PairDetour, &g_originalPair) || !Entry<0x00520000, Word, Word, Word>::Install() ||
        !Entry<0x00520090, Word, Word, Word>::Install() ||
        !Hook(g_start, &StepDetour<kStepComponent, g_originalStart>, &g_originalStart) ||
        !Hook(g_run, &StepDetour<kTaskComponent, g_originalRun>, &g_originalRun)) {
        FCSE::Logf("animation: the animations' clock was not found, so the player's are as slow as everyone's");
        return false;
    }
    g_installed = true;
    if (!Hook(g_startPose, &StepDetour<kPoseStepComponent, g_originalStartPose>, &g_originalStartPose) ||
        !Hook(g_runPose, &StepDetour<kPoseTaskComponent, g_originalRunPose>, &g_originalRunPose)) {
        FCSE::Logf("animation: the weapon's pose cannot be timed, so the sights can trail the arms");
    }
    if (!Hook(g_handItem, &HandItemDetour, &g_originalHandItem)) {
        FCSE::Logf("animation: the items put in the player's hands cannot be told apart, so a syringe can be out of step");
    }
    if (!g_component || !g_full || !Hook(g_drive, &DriveDetour, &g_originalDrive) ||
        !Hook(g_cue, &CueDetour, &g_originalCue)) {
        FCSE::Logf("animation: what the player opens cannot be told apart, so a door can stay shut or stop halfway");
    }
    return true;
}
