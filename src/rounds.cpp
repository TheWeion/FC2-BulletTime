#include "rounds.h"

#include "engine.h"
#include "flight.h"
#include "screen.h"
#include "wake.h"

#include <algorithm>
#include <vector>

namespace {
    using BulletTime::Ahead;
    using BulletTime::Field;
    using BulletTime::Hit;
    using BulletTime::Path;

    // A gun's queue entry for a fired round: the handle of its ray's result, then the ray.
    struct Entry {
        uint32_t handle;
        Path path;
        uint8_t rest[0x1C];
    };
    static_assert(sizeof(Entry) == 0x38, "the engine's own queue entry");

    // The hits a cast hands back; bit 0 of the capacity says the storage is not ours to free.
    struct RayHits {
        const Hit* data;
        uint32_t size;
        uint32_t capacity;
    };
    constexpr uint32_t kBorrowed = 1;

    // CPhysQueryFilter, and the layers a bullet hits. The flag clips a ray to the world's bounds.
    struct Filter {
        void* vtable;
        uint32_t layers;
        uint32_t group;
    };
    constexpr uint32_t kBulletLayers = 0x5BB;
    constexpr uint32_t kInWorld = 4;

    // CWeaponFireBulletStrategy: ApplyDelayBullet, run for each fired round once its ray is cast, and the
    // destructor.
    using ApplyFn = void(__fastcall*)(uint8_t* strategy, void* unused, const Entry* entry);
    using DestroyFn = void(__fastcall*)(uint8_t* strategy, void* unused);
    FCSE::Relocation<ApplyFn> g_apply{FCSE::Uplay(0x00115680)};
    FCSE::Relocation<DestroyFn> g_destroy{FCSE::Uplay(0x00111B00)};
    ApplyFn g_originalApply = nullptr;
    DestroyFn g_originalDestroy = nullptr;

    // In the strategy: its fire properties, the tracer's texture and its distortion's, and how many rounds
    // until the next tracer. In the properties: the tracer's width.
    constexpr ptrdiff_t kProperties = 0x50;
    constexpr ptrdiff_t kTexture = 0x80;
    constexpr ptrdiff_t kDistortionTexture = 0x88;
    constexpr ptrdiff_t kTracerCountdown = 0x168;
    constexpr ptrdiff_t kTracerWidth = 0x4EC;

    // The physics system: the result of a delayed ray, by handle, and a ray cast at once.
    using ResultFn = const RayHits*(__fastcall*)(void* system, void* unused, uint32_t handle);
    using CastFn = void(__fastcall*)(void* system, void* unused, const float* from, const float* delta,
                                     RayHits* hits, const Filter* filter, void* ignored, uint32_t flags);
    using MakeFilterFn = Filter*(__fastcall*)(Filter* filter, void* unused, uint32_t layers, uint32_t group);
    using FreeFn = void(__cdecl*)(const void* memory);
    FCSE::Relocation<ResultFn> g_result{FCSE::Uplay(0x0048DD50)};
    FCSE::Relocation<CastFn> g_cast{FCSE::Uplay(0x0048DD30)};
    FCSE::Relocation<MakeFilterFn> g_makeFilter{FCSE::Uplay(0x0048EC40)};
    FCSE::Relocation<FreeFn> g_free{FCSE::Uplay(0x00228AD0)};
    FCSE::Relocation<void**> g_physics{FCSE::Uplay(0x01613D60)};
    ResultFn g_originalResult = nullptr;
    Filter g_filter = {};

    // CBulletTracerManager. Update runs once a frame with the game's seconds, on the manager's second base.
    using AddTraceFn = void(__fastcall*)(uint8_t* manager, void* unused, const float* start, const float* end,
                                         float speed, float length, float distortionLength, float width,
                                         const void* texture, const void* distortionTexture);
    using UpdateTracesFn = void(__fastcall*)(uint8_t* base, void* unused, float seconds, uint32_t unread);
    FCSE::Relocation<AddTraceFn> g_addTrace{FCSE::Uplay(0x00102530)};
    FCSE::Relocation<UpdateTracesFn> g_updateTraces{FCSE::Uplay(0x001022D0)};
    constexpr ptrdiff_t kSecondBase = 4;
    AddTraceFn g_originalAddTrace = nullptr;
    UpdateTracesFn g_originalUpdateTraces = nullptr;

    // In ApplyDelayBullet, past the hits: the test that starts the shot's sound and flash.
    FCSE::Relocation<uint8_t*> g_shotEffects{FCSE::Pattern("80 7C 24 1F 00 0F 84 ?? ?? ?? ?? 8B CF E8")};
    // And the tracer's countdown, only read here: its jump leads to the function's end.
    FCSE::Relocation<uint8_t*> g_countdownTest{
        FCSE::Pattern("8B 87 68 01 00 00 85 C0 0F 84 ?? ?? ?? ?? 8B 4F 50")};
    constexpr ptrdiff_t kEndJump = 0x08;
    uintptr_t g_end = 0;

    // Nearer than this a shot hits at once: its flight would not be seen, and the shooter's own body can
    // be in the ray.
    constexpr float kNearest = 3.0f;
    // A hit this far behind a round is still ahead of it, for the rounding.
    constexpr float kSlack = 0.05f;
    // A streak short and wide enough to look like a bullet, not a beam.
    constexpr float kStreakLength = 3.0f;
    constexpr float kStreakWidth = 0.03f;
    // Where a tracer the engine leaves out starts, from the eye: ahead, right and down, about the muzzle.
    constexpr float kMuzzle[3] = {0.8f, 0.12f, 0.1f};
    // More rounds in the air than this and the rest hit at once: each casts a ray every frame.
    constexpr size_t kMostRounds = 256;

    struct Round {
        // The gun's strategy, or null once the gun is gone.
        uint8_t* strategy;
        Entry entry;
        float flown;
        // How far its tracer goes.
        float traced;
    };
    std::vector<Round> g_rounds;
    std::vector<BulletTime::Wake> g_wakes;

    bool g_flying = false;
    float g_speed = 150.0f;

    // Which part of ApplyDelayBullet is running for one of our rounds.
    enum class Part { Whole, Shot, Impact };
    Part g_part = Part::Whole;
    // While it is, what the round's handle gives for its ray.
    uint32_t g_handle = 0;
    RayHits g_hits = {};
    // Metres around the eye in which a hit is the player's own body.
    constexpr float kOwnBody = 1.0f;

    // Whether the shot part left a tracer, and the manager it is left with, once that has run a frame.
    bool g_traced = false;
    uint8_t* g_manager = nullptr;

    // Runs ApplyDelayBullet, other plugins' hooks and all, for one part of a round.
    void Run(Part part, uint8_t* strategy, const Entry& entry, const RayHits& hits) {
        g_part = part;
        g_handle = entry.handle;
        g_hits = hits;
        g_apply(strategy, nullptr, &entry);
        g_part = Part::Whole;
    }

    void AddWake(const float* start, const float* end) {
        BulletTime::Wake wake = {{}, g_speed};
        for (int i = 0; i < 3; i++) {
            wake.path.start[i] = start[i];
            wake.path.delta[i] = end[i] - start[i];
        }
        if (wake.path.Length() > 0.0f) {
            g_wakes.push_back(wake);
        }
    }

    // Leaves a tracer from `start` to `to` metres along the round's path, for a gun that has one.
    // shortcut: a tracer whose round is stopped early by someone stepping in flies on to its old end;
    // end it in the manager's list if that is ever noticed.
    void Trace(Round& round, const float (&start)[3], float to) {
        round.traced = to;
        float end[3];
        round.entry.path.At(to, end);
        AddWake(start, end);
        if (g_manager == nullptr || Field<void*>(round.strategy, kTexture) == nullptr) {
            return;
        }
        const uint8_t* properties = Field<uint8_t*>(round.strategy, kProperties);
        g_addTrace(g_manager, nullptr, start, end, g_speed, kStreakLength, 0.0f,
                   (std::max)(Field<float>(properties, kTracerWidth), kStreakWidth), round.strategy + kTexture,
                   round.strategy + kDistortionTexture);
    }

    void __fastcall ApplyDetour(uint8_t* strategy, void* unused, const Entry* entry) {
        const RayHits* hits = nullptr;
        if (g_part == Part::Whole && g_flying && g_rounds.size() < kMostRounds && entry->path.Length() > kNearest) {
            hits = g_originalResult(*g_physics.get(), nullptr, entry->handle);
        }
        const float first =
            hits != nullptr ? BulletTime::HitsAhead(entry->path, hits->data, hits->size, 0.0f).first : 0.0f;
        if (first <= kNearest) {
            g_originalApply(strategy, unused, entry);
            return;
        }

        // The shot alone: a ray that ends where the round is going and hits nothing. Every round in bullet
        // time leaves a tracer, and the gun's own count of them goes on as it was.
        Entry shot = *entry;
        for (float& axis : shot.path.delta) {
            axis *= first / entry->path.Length();
        }
        Round round{strategy, *entry, 0.0f, first};
        const uint32_t countdown = Field<uint32_t>(strategy, kTracerCountdown);
        Field<uint32_t>(strategy, kTracerCountdown) = 1;
        g_traced = false;
        Run(Part::Shot, strategy, shot, {});
        Field<uint32_t>(strategy, kTracerCountdown) = countdown;
        // The engine leaves none for a shooter in first person.
        if (!g_traced) {
            float start[3];
            round.entry.path.Beside(kMuzzle, start);
            Trace(round, start, first);
        }
        g_rounds.push_back(round);
    }

    const RayHits* __fastcall ResultDetour(void* system, void* unused, uint32_t handle) {
        return g_part != Part::Whole && handle == g_handle ? &g_hits : g_originalResult(system, unused, handle);
    }

    void __fastcall DestroyDetour(uint8_t* strategy, void* unused) {
        for (Round& round : g_rounds) {
            if (round.strategy == strategy) {
                round.strategy = nullptr;
            }
        }
        g_originalDestroy(strategy, unused);
    }

    void OnShotEffects(FCSE_MidHookContext* ctx) {
        if (g_part == Part::Impact) {
            ctx->eip = g_end;
        }
    }

    void __fastcall AddTraceDetour(uint8_t* manager, void* unused, const float* start, const float* end, float speed,
                                   float length, float distortionLength, float width, const void* texture,
                                   const void* distortionTexture) {
        if (g_part == Part::Shot) {
            g_traced = true;
            AddWake(start, end);
            speed = g_speed;
            length = (std::min)(length, kStreakLength);
            width = (std::max)(width, kStreakWidth);
        }
        g_originalAddTrace(manager, unused, start, end, speed, length, distortionLength, width, texture,
                           distortionTexture);
    }

    // What is on a path now, from `from` metres along it.
    Ahead Look(const Path& path, float from) {
        RayHits hits = {};
        g_cast(*g_physics.get(), nullptr, path.start, path.delta, &hits, &g_filter, nullptr, kInWorld);
        const Ahead ahead = BulletTime::HitsAhead(path, hits.data, hits.size, from);
        if (hits.data != nullptr && (hits.capacity & kBorrowed) == 0) {
            g_free(hits.data);
        }
        return ahead;
    }

    // Flies one round for `seconds`; false when it is done.
    bool Fly(Round& round, float seconds) {
        const Ahead ahead = Look(round.entry.path, round.flown - kSlack);
        const float to = round.flown + g_speed * seconds;
        if (ahead.count > 0 && ahead.first <= to) {
            // The engine's walk through the hits does the rest: what the round pierces, whom it hurts.
            Run(Part::Impact, round.strategy, round.entry, {ahead.hits.data(), ahead.count, kBorrowed});
            return false;
        }
        round.flown = to;
        if (to >= round.entry.path.Length()) {
            return false;
        }
        if (to > round.traced) {
            // Its target got out of the way.
            float start[3];
            round.entry.path.At(to, start);
            Trace(round, start, ahead.first);
        }
        return true;
    }

    // Whether the eye sees the round a wake follows, or where it ended.
    bool InSight(const BulletTime::Wake& wake, const float (&eye)[3]) {
        float at[3];
        wake.path.At((std::min)(wake.flown, wake.path.Length()), at);
        Path sight = {{eye[0], eye[1], eye[2]}, {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]}};
        const float far = sight.Length();
        // Up to just short of the round, which may have ended on a wall.
        return far <= 2.0f * kOwnBody || Look(sight, kOwnBody).first > far - 0.5f;
    }

    // Moves the wakes on and hands them to the screen.
    // shortcut: a whole wake is hidden or shown by whether its round is in sight, as the finished picture has
    // no depth left to test; a wake half behind a wall needs the engine's linear depth.
    void MoveWakes(float seconds) {
        float eye[3];
        const bool seen = BulletTime::Screen::Eye(eye);
        for (BulletTime::Wake& wake : g_wakes) {
            wake.flown += wake.speed * seconds;
            const float step = seen && InSight(wake, eye) ? 0.34f : -0.34f;
            wake.shown = std::clamp(wake.shown + step, 0.0f, 1.0f);
        }
        std::erase_if(g_wakes, [](const BulletTime::Wake& wake) { return wake.Done(); });
        BulletTime::Screen::SetWakes(g_wakes);
    }

    // Before the manager walks its traces, which adding one would move under it.
    void __fastcall UpdateTracesDetour(uint8_t* base, void* unused, float seconds, uint32_t unread) {
        g_manager = base - kSecondBase;
        if (seconds > 0.0f && !g_rounds.empty()) {
            // A hit can destroy a gun, whose rounds are then marked, and fire others, so by index and by copy.
            for (size_t i = 0; i < g_rounds.size(); i++) {
                Round round = g_rounds[i];
                if (round.strategy == nullptr) {
                    continue;
                }
                const bool on = Fly(round, seconds);
                if (!on) {
                    g_rounds[i].strategy = nullptr;
                } else if (g_rounds[i].strategy != nullptr) {
                    g_rounds[i] = round;
                }
            }
            std::erase_if(g_rounds, [](const Round& round) { return round.strategy == nullptr; });
        }
        if (seconds > 0.0f && !g_wakes.empty()) {
            MoveWakes(seconds);
        }
        g_originalUpdateTraces(base, unused, seconds, unread);
    }
}

bool BulletTime::Rounds::Install() {
    const FCSE_PluginAPI* api = FCSE::ApiPointer();
    if (!g_apply || !g_destroy || !g_result || !g_cast || !g_makeFilter || !g_free || !g_physics || !g_addTrace ||
        !g_updateTraces || !g_shotEffects || !g_countdownTest) {
        FCSE::Logf("rounds: the shot was not found in this build, so rounds hit at once in bullet time too");
        return false;
    }
    const uint8_t* jump = g_countdownTest.get() + kEndJump;
    g_end = reinterpret_cast<uintptr_t>(jump) + 6 + Field<int32_t>(jump, 2);
    g_makeFilter(&g_filter, nullptr, kBulletLayers, 0);

    // The shot's own hook goes last: until it is in, none of the others does anything.
    const bool installed = Hook(g_destroy, &DestroyDetour, &g_originalDestroy) &&
                           Hook(g_result, &ResultDetour, &g_originalResult) &&
                           Hook(g_addTrace, &AddTraceDetour, &g_originalAddTrace) &&
                           Hook(g_updateTraces, &UpdateTracesDetour, &g_originalUpdateTraces) &&
                           api->MidHook(g_shotEffects.get(), &OnShotEffects) &&
                           Hook(g_apply, &ApplyDetour, &g_originalApply);
    if (!installed) {
        FCSE::Logf("rounds: the shot cannot be hooked, so rounds hit at once in bullet time too");
    }
    return installed;
}

void BulletTime::Rounds::SetFlying(bool flying) { g_flying = flying; }

void BulletTime::Rounds::SetSpeed(float metres) { g_speed = metres; }

void BulletTime::Rounds::Clear() {
    g_rounds.clear();
    g_wakes.clear();
    Screen::SetWakes(g_wakes);
    g_manager = nullptr;
}
