#include "animation.h"

#include "engine.h"
#include "player.h"

#include <cstdint>
#include <unordered_map>

namespace {
    using BulletTime::Field;

    // The animation system's context, which holds the clock: a float of seconds, moved on once a frame.
    FCSE::Relocation<uint8_t**> g_context{FCSE::Uplay(0x01605630)};
    constexpr ptrdiff_t kClock = 0x10;

    // How far a component's clock is ahead of the world's. It is the component's for good, or its clips, which
    // are timed from when they started, would jump as bullet time ends or the gun is dropped. A component made
    // where an old one was takes over its lead, which does no harm: all it sees is one steady clock.
    struct Lead {
        float seconds = 0.0f;
        // The world's clock as of the last time this grew.
        float grown = -1.0f;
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
            *m_clock = *g_world + (lead != g_leads.end() ? lead->second.seconds : 0.0f);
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

    private:
        static inline const float* g_world = nullptr;
        float* m_clock = nullptr;
        float m_was = 0.0f;
        const float* m_worldWas = nullptr;
    };

    // Once a frame for each of the player's components, before anything in it asks the time.
    void Grow(const void* component) {
        const float extra = BulletTime::Player::ExtraSeconds();
        const uint8_t* context = *g_context.get();
        if (extra <= 0.0f || context == nullptr) {
            return;
        }
        Lead& lead = g_leads[component];
        const float now = OwnClock::World(context);
        if (lead.grown != now) {
            lead.grown = now;
            lead.seconds += extra;
        }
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

    template <ptrdiff_t Component, StepFn& Original>
    void __fastcall StepDetour(uint8_t* step, void* unused, float seconds, uint32_t mask) {
        const void* component = Field<const void*>(step, Component);
        Grow(component);
        const OwnClock clock(component);
        Original(step, unused, seconds, mask);
    }

    // The component's functions through which the rest of the game asks for a clip or for where one is, all
    // __thiscall: the simple component's start of a clip, then the full one's. A clip started by the world's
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
    using Word = uint32_t;

    // Starts a clip on two components at once, a gun and the arms that draw it, both timed by the first's
    // clock. From here on they share the one further ahead, so that neither goes back: a gun out for less of
    // the bullet time than the arms would otherwise be seconds behind in it, and held where it does not belong.
    using PairFn = uint32_t(__fastcall*)(void* component, void* unused, Word clip, void* partner, Word a, Word b);
    PairFn g_originalPair = nullptr;
    uint32_t __fastcall PairDetour(void* component, void* unused, Word clip, void* partner, Word a, Word b) {
        const auto one = g_leads.find(component);
        const auto other = g_leads.find(partner);
        if (one != g_leads.end() || other != g_leads.end()) {
            const Lead first = one != g_leads.end() ? one->second : Lead{};
            const Lead second = other != g_leads.end() ? other->second : Lead{};
            const Lead ahead = first.seconds >= second.seconds ? first : second;
            g_leads[component] = ahead;
            g_leads[partner] = ahead;
        }
        const OwnClock clock(component);
        return g_originalPair(component, unused, clip, partner, a, b);
    }
}

bool BulletTime::Animation::Install() {
    // The steps last: until they are in, no component has a clock of its own.
    if (!g_context || !g_run || !g_start || !Entry<0x005178E0, Word, Word>::Install() ||
        !Entry<0x0051F3A0, Word, Word, Word>::Install() || !Entry<0x0051F920, Word, Word, Word, Word>::Install() ||
        !Hook(FCSE::Relocation<PairFn>{FCSE::Uplay(0x00521EB0)}, &PairDetour, &g_originalPair) || !Entry<0x00520000, Word, Word, Word>::Install() ||
        !Entry<0x00520090, Word, Word, Word>::Install() ||
        !Hook(g_start, &StepDetour<kStepComponent, g_originalStart>, &g_originalStart) ||
        !Hook(g_run, &StepDetour<kTaskComponent, g_originalRun>, &g_originalRun)) {
        FCSE::Logf("animation: the animations' clock was not found, so the player's are as slow as everyone's");
        return false;
    }
    return true;
}
