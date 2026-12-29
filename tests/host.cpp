// host.exe <Dunia.dll>: loads the plugin as FCSE does, onto the game's real image with the engine's own
// functions faked, and fires rounds through it. Steam build only, as its addresses are used as they are.
#include "clock.h"
#include "engine.h"
#include "flight.h"
#include "rounds.h"
#include "hud.h"
#include "player.h"
#include "sound.h"

#include <windows.h>

#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" bool FCSE_Load(const FCSE_PluginAPI* api);

using namespace BulletTime;

namespace {
    uint8_t* g_base = nullptr;
    size_t g_code = 0;
    std::map<uint32_t, void*> g_fakes;
    std::map<uint32_t, FCSE_MidHookHandler> g_mids;
    int g_settings = 0;

    void Jump(uint8_t* from, void* to) {
        DWORD was;
        VirtualProtect(from, 5, PAGE_EXECUTE_READWRITE, &was);
        from[0] = 0xE9;
        const int32_t offset = static_cast<int32_t>(static_cast<uint8_t*>(to) - from - 5);
        std::memcpy(from + 1, &offset, 4);
    }

    uintptr_t ResolveFrom(FCSE_GameBuild, uint32_t rva) { return reinterpret_cast<uintptr_t>(g_base + rva); }

    uintptr_t FindPattern(const char* pattern, uint32_t*) {
        std::vector<int> bytes;
        for (const char* p = pattern; *p != '\0'; p += p[2] == ' ' ? 3 : 2) {
            bytes.push_back(p[0] == '?' ? -1 : std::stoi(std::string(p, 2), nullptr, 16));
        }
        uintptr_t found = 0;
        for (size_t at = 0x1000; at + bytes.size() < g_code; at++) {
            size_t i = 0;
            while (i < bytes.size() && (bytes[i] < 0 || g_base[at + i] == bytes[i])) {
                i++;
            }
            if (i == bytes.size()) {
                assert(found == 0);
                found = reinterpret_cast<uintptr_t>(g_base + at);
            }
        }
        return found;
    }

    bool HookFn(void* target, void* detour, void** original) {
        const uint32_t rva = static_cast<uint32_t>(static_cast<uint8_t*>(target) - g_base);
        const auto fake = g_fakes.find(rva);
        *original = fake != g_fakes.end() ? fake->second : nullptr;
        Jump(static_cast<uint8_t*>(target), detour);
        return true;
    }

    bool MidHookFn(void* target, FCSE_MidHookHandler handler) {
        g_mids[static_cast<uint32_t>(static_cast<uint8_t*>(target) - g_base)] = handler;
        return true;
    }

    void LogFn(const char* line) { std::printf("  log: %s\n", line); }

    bool RegisterFn(const char*, const FCSE_Setting* settings, size_t count) {
        for (size_t i = 0; i < count; i++) {
            // The defaults are given by place in the list, so what they say is checked here.
            for (const auto& [name, said] : {std::pair{"Game speed (%)", "30"}, std::pair{"Player speed (%)", "60"},
                                             std::pair{"Duration (s)", "15"}, std::pair{"Bullet speed (m/s)", "150"}}) {
                assert(std::strcmp(settings[i].name, name) != 0 ||
                       std::strcmp(settings[i].choices[settings[i].defaultValue.asChoice], said) == 0);
            }
            settings[i].onChanged(&settings[i].defaultValue, settings[i].userdata);
        }
        g_settings = static_cast<int>(count);
        return true;
    }

    // --- the engine, as far as a shot goes ---
    struct Hits {
        const Hit* data;
        uint32_t size, capacity;
    };
    std::vector<Hit> g_scene;
    Hits g_sceneHits;
    struct Applied {
        uint32_t hits;
        float first;
        float length;
        bool effects;
    };
    std::vector<Applied> g_applied;
    struct Traced {
        float start[3], end[3], speed;
    };
    std::vector<Traced> g_traces;
    alignas(16) uint8_t g_system[0x200], g_world[0x200], g_timer[0x100], g_gun[0x200], g_properties[0x600], g_manager[0x100];
    bool g_dieOnImpact = false;

    template <class Fn>
    Fn At(uint32_t rva) {
        return reinterpret_cast<Fn>(g_base + rva);
    }

    Hits* __fastcall FakeResult(void*, void*, uint32_t) {
        g_sceneHits = {g_scene.data(), static_cast<uint32_t>(g_scene.size()), 1};
        return &g_sceneHits;
    }

    void __fastcall FakeCast(void*, void*, const float*, const float*, Hits* hits, const void*, void*, uint32_t) {
        *hits = {g_scene.data(), static_cast<uint32_t>(g_scene.size()), 1};
    }

    // Does what ApplyDelayBullet does with the parts the plugin steers.
    void __fastcall FakeApply(uint8_t* gun, void*, const uint8_t* entry) {
        const Hits* hits = At<Hits*(__fastcall*)(void*, void*, uint32_t)>(0x48DD50)(g_system, nullptr, Field<uint32_t>(entry, 0));
        FCSE_MidHookContext ctx = {};
        ctx.eip = reinterpret_cast<uintptr_t>(g_base + 0x116369);
        g_mids.at(0x116369)(&ctx);
        const bool effects = ctx.eip == reinterpret_cast<uintptr_t>(g_base + 0x116369);
        assert(effects || ctx.eip == reinterpret_cast<uintptr_t>(g_base + 0x116719));
        g_applied.push_back({hits->size, hits->size > 0 ? hits->data[0].point[0] : 0.0f, Field<float>(entry, 0x10), effects});
        if (!effects && g_dieOnImpact) {
            At<void(__fastcall*)(uint8_t*, void*)>(0x111B00)(gun, nullptr);
        }
    }

    void __fastcall FakeAddTrace(uint8_t* manager, void*, const float* start, const float* end, float speed, float, float,
                                 float, const void*, const void*) {
        assert(manager == g_manager);
        g_traces.push_back({{start[0], start[1], start[2]}, {end[0], end[1], end[2]}, speed});
    }
    void __fastcall FakeUpdateTraces(uint8_t*, void*, float, uint32_t) {}
    void __fastcall FakeDestroy(uint8_t*, void*) {}
    void __cdecl FakeVoice(void*, int32_t* out, int32_t) { out[0] = 0x10000; }
    // The player's gun, its muzzle half a metre right of the shot, and the player.
    alignas(16) uint8_t g_equipment[0x40], g_pawn[0x40], g_pawnData[0x400], g_playerEntity[0x100], g_gunEntity[0x100];
    alignas(16) uint8_t g_gunProxy[0x10], g_playerProxy[0x10], g_terminal[0x10], g_implementation[0x10];
    bool g_playersGun = false;
    uint8_t* __cdecl FakeTerminal() { return g_terminal; }
    const uint8_t* __fastcall FakeWielder(const uint8_t*) { return g_playersGun ? g_pawn : nullptr; }
    void __fastcall FakeLock(uint8_t*) {}
    uint8_t* __fastcall FakeGraphic(uint8_t* entity) { return entity; }
    void __fastcall FakeBone(uint8_t* graphic, void*, int32_t bone, float* matrix) {
        assert(graphic == g_gunEntity && bone == 3 && reinterpret_cast<uintptr_t>(matrix) % 16 == 0);
        matrix[12] = 0.5f;
        matrix[13] = -0.5f;
    }
    // A buffer's pitch, worked out into the voice, and the samples a second it is then set to.
    uint32_t g_bufferRate = 0;
    void __fastcall FakePrepare(void*, void*, void*, uint8_t* voice) {
        int32_t out[8] = {};
        At<void(__cdecl*)(void*, int32_t*, int32_t)>(0xA66AA0)(voice, out, 0);
        Field<int32_t>(voice, 0x14) = out[0];
    }
    void __fastcall FakeSetRate(void*, void*, void*, uint8_t* voice, uint32_t rate) {
        g_bufferRate = static_cast<uint32_t>(static_cast<uint64_t>(rate) * Field<uint32_t>(voice, 0x14) >> 16);
    }
    // Each entity's animation component, in two steps: one run at once, one started as a job. Each notes the clock it reads, and the first asks the other's component for a clip.
    alignas(4) uint8_t g_animation[0x20];
    alignas(4) uint8_t g_components[2][0x20], g_steps[2][2][0x100];
    float g_read[2][2] = {};
    float g_entryRead = 0.0f;
    uint32_t __fastcall FakeEntry(void*, void*, uint32_t, uint32_t) {
        g_entryRead = Field<float>(g_animation, 0x10);
        return 7;
    }
    // An item's component, and its being put in a hand, which starts its clip.
    alignas(4) uint8_t g_item[0x20];
    void __cdecl FakeHandItem(const uint8_t*, void*, void*, void*, void*) {
        At<uint32_t(__fastcall*)(void*, void*, uint32_t, uint32_t)>(0x5178E0)(g_item, nullptr, 0, 0);
    }
    uint32_t __fastcall FakePair(void*, void*, uint32_t, void*, uint32_t, uint32_t) {
        g_entryRead = Field<float>(g_animation, 0x10);
        return 9;
    }
    int IndexOf(const uint8_t* component) { return component == g_components[1] ? 1 : 0; }
    void __fastcall ReadAtOnce(uint8_t* component, void*, float, uint32_t) {
        At<uint32_t(__fastcall*)(void*, void*, uint32_t, uint32_t)>(0x5178E0)(g_components[1 - IndexOf(component)],
                                                                             nullptr, 0, 0);
        g_read[IndexOf(component)][0] = Field<float>(g_animation, 0x10);
    }
    void __fastcall ReadInJob(uint8_t* component, void*, void*, float, uint32_t) {
        g_read[IndexOf(component)][1] = Field<float>(g_animation, 0x10);
    }
    // As the engine's own two do, from the task inside the step and from the step.
    void __fastcall FakeRun(uint8_t* task, void*, float seconds, uint32_t mask) {
        Field<void(__fastcall*)(void*, void*, float, uint32_t)>(task, 0x10)(Field<void*>(task, 0x30), nullptr, seconds, mask);
    }
    void __fastcall FakeStart(uint8_t* step, void*, float seconds, uint32_t mask) {
        Field<void(__fastcall*)(void*, void*, void*, float, uint32_t)>(step, 0xB0)(Field<void*>(step, 0xC0), nullptr,
                                                                                  step + 4, seconds, mask);
    }
    void UpdateAnimation(int i, float seconds) {
        using StepFn = void(__fastcall*)(uint8_t*, void*, float, uint32_t);
        At<StepFn>(0x5177B0)(g_steps[i][0] + 0x90, nullptr, seconds, 0);
        At<StepFn>(0x517800)(g_steps[i][1], nullptr, seconds, 0);
    }
    // Walks a list of two entities as the engine's loop does, noting the seconds each is given.
    float g_given[2] = {};
    float g_tasksGiven[8] = {};
    // The clock as gameplay code in each entity's update finds it.
    float g_bare[2] = {};
    const uint8_t* g_entities[2][2] = {{g_gunEntity, nullptr}, {g_playerEntity, nullptr}};
    void __fastcall FakeUpdateEntities(void*, void*, float seconds, uint32_t) {
        alignas(4) uint8_t stack[0x460] = {};
        Field<float>(stack, 0x45C) = seconds;
        for (int i = 0; i < 2; i++) {
            FCSE_MidHookContext ctx = {};
            ctx.ebx = reinterpret_cast<uintptr_t>(g_entities[i]);
            ctx.esp = reinterpret_cast<uintptr_t>(stack);
            g_mids.at(0x4E75C7)(&ctx);
            g_given[i] = Field<float>(stack, 0x45C);
            g_bare[i] = Field<float>(g_animation, 0x10);
            // One with a list has its animation run by the fourth task in it, the player's.
            const auto* tasks = reinterpret_cast<const uint8_t* const*>(g_entities[i][1]);
            for (int task = 0; tasks != nullptr && tasks[task] != nullptr; task++) {
                ctx.edi = reinterpret_cast<uintptr_t>(tasks + task);
                g_mids.at(0x4E75D4)(&ctx);
                g_tasksGiven[task] = Field<float>(stack, 0x45C);
                if (task == 3) {
                    UpdateAnimation(i, g_tasksGiven[task]);
                }
            }
            if (tasks == nullptr) {
                UpdateAnimation(i, g_given[i]);
            }
        }
    }
    // A thrown grenade: its proxy, its entity and its explosive.
    alignas(4) uint8_t g_grenadeProxy[0x10], g_grenade[0x100], g_explosive[0x200];
    int g_unlisted = 0, g_freed = 0;
    uint8_t** __fastcall FakeSpawn(void*, void*, uint8_t** made) {
        ++Field<int32_t>(g_grenadeProxy, 8);
        *made = g_grenadeProxy;
        return made;
    }
    void __fastcall FakeUnlist(uint8_t* proxy) { g_unlisted += proxy == g_grenadeProxy; }
    void __cdecl FakeFree(void* memory) { g_freed += memory == g_grenadeProxy; }
    // A door, whose component plays its part of the clip of whoever drives it, of those it is attached to.
    alignas(4) uint8_t g_doorProxy[0x10], g_door[0x100], g_doorComponent[0x20];
    void __fastcall FakeAttach(void*, void*, const void*, uint8_t* proxy, uint32_t, const void*, const void*, uint32_t) {
        // As the engine's, it lets go of the proxy it was handed.
        Field<void*>(proxy, 0xC) = nullptr;
    }
    alignas(4) uint8_t g_driverProxy[0x10], g_driverEntity[0x10];
    void* g_driver = nullptr;
    void __fastcall FakeDrive(void*, void*, uint8_t* proxy, uint32_t, uint32_t) {
        g_entryRead = Field<float>(g_animation, 0x10);
        Field<void*>(proxy, 0xC) = nullptr;
    }
    void __fastcall FakeCue(void*, void*, uint8_t* proxy, uint32_t) { FakeDrive(nullptr, nullptr, proxy, 0, 0); }
    void* __fastcall FakeComponent(uint8_t* entity, void*, const void* type) {
        if (entity == g_driverEntity) {
            return type == g_base + 0xFDF190 ? g_driver : nullptr;
        }
        if (entity == g_door) {
            return type == g_base + 0xFDF2F0 ? g_doorComponent : nullptr;
        }
        return entity == g_grenade && type == g_base + 0xFDF308 ? g_explosive : nullptr;
    }
    void __fastcall FakeExplode(uint8_t* explosive) { Field<bool>(explosive, 0x155) = true; }
    // The held weapon's pose, whose steps are laid out a little apart from the animation's.
    void __fastcall FakeRunPose(uint8_t* task, void*, float, uint32_t) {
        g_entryRead = Field<void*>(task, 0x28) != nullptr ? Field<float>(g_animation, 0x10) : -1.0f;
    }
    void __fastcall FakeStartPose(uint8_t* step, void*, float, uint32_t) {
        g_entryRead = Field<void*>(step, 0xB8) != nullptr ? Field<float>(g_animation, 0x10) : -1.0f;
    }
    // Eases a metre a second toward 4.
    // The speed the animation is told.
    float g_animated = 0.0f;
    void __fastcall FakeAnimate(uint8_t* beautifier, void*, float) {
        g_animated = Field<float>(Field<uint8_t*>(Field<uint8_t*>(beautifier, 0x10), 0x10), 0x380);
    }
    void __fastcall FakeSpeed(uint8_t*, void*) {
        float& speed = Field<float>(g_pawnData, 0x1F0);
        speed = (std::min)(speed + 1.0f, 4.0f);
    }
    double g_lookSeconds = 0.0;
    void __fastcall FakeLook(uint8_t*, void*) { g_lookSeconds = Field<double>(g_timer, 0x38); }

    void Fire() {
        alignas(4) uint8_t entry[0x38] = {};
        Field<uint32_t>(entry, 0) = 77;
        Field<float>(entry, 0x10) = 300.0f; // 300 m along +X from the origin
        Field<float>(entry, 0x1C) = 1.0f;
        // From a stack aligned to only 4, each way in turn, as the game promises no more.
        static uint32_t calls = 0;
        const uint32_t shift = calls++ % 4 * 4;
        void* gun = g_gun;
        asm volatile("sub %1, %%esp; push %2; call *%3; add %1, %%esp"
                     : "+c"(gun)
                     : "S"(shift), "D"(entry), "b"(g_base + 0x115680)
                     : "eax", "edx", "memory", "cc");
    }
    void Frame(float seconds) {
        At<void(__fastcall*)(uint8_t*, void*, float, uint32_t)>(0x1022D0)(g_manager + 4, nullptr, seconds, 0);
    }
    Hit Target(float x) { return {{x, 0.0f, 0.0f}, {}}; }
    void Reset() {
        g_applied.clear();
        g_traces.clear();
    }
}

int main(int argc, char** argv) {
    assert(argc == 2);
    g_base = reinterpret_cast<uint8_t*>(LoadLibraryExA(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES));
    assert(g_base != nullptr);
    g_code = 0xDFF000;

    g_fakes = {{0x115680, reinterpret_cast<void*>(&FakeApply)},     {0x48DD50, reinterpret_cast<void*>(&FakeResult)},
               {0x102530, reinterpret_cast<void*>(&FakeAddTrace)},  {0x1022D0, reinterpret_cast<void*>(&FakeUpdateTraces)},
               {0x111B00, reinterpret_cast<void*>(&FakeDestroy)},   {0xA66AA0, reinterpret_cast<void*>(&FakeVoice)},
               {0x143C40, reinterpret_cast<void*>(&FakeLook)},
               {0x4E7480, reinterpret_cast<void*>(&FakeUpdateEntities)},
               {0x143DE0, reinterpret_cast<void*>(&FakeSpeed)},
               {0x9F2B0, reinterpret_cast<void*>(&FakeAnimate)},
               {0xAC190, reinterpret_cast<void*>(&FakeAnimate)},
               {0x5178E0, reinterpret_cast<void*>(&FakeEntry)},
               {0xA4A2A0, reinterpret_cast<void*>(&FakePrepare)},
               {0xA4A180, reinterpret_cast<void*>(&FakeSetRate)},
               {0x521EB0, reinterpret_cast<void*>(&FakePair)},
               {0x13B5B0, reinterpret_cast<void*>(&FakeHandItem)},
               {0x517160, reinterpret_cast<void*>(&FakeDrive)},
               {0x517400, reinterpret_cast<void*>(&FakeCue)},
               {0x5177B0, reinterpret_cast<void*>(&FakeRun)},
               {0x603C0, reinterpret_cast<void*>(&FakeRunPose)},
               {0x60420, reinterpret_cast<void*>(&FakeStartPose)},
               {0x1AABE0, reinterpret_cast<void*>(&FakeSpawn)},
               {0x517800, reinterpret_cast<void*>(&FakeStart)}};
    *At<void**>(0x1605630) = g_animation;
    for (int i = 0; i < 2; i++) {
        Field<void*>(g_steps[i][0], 0xA0) = reinterpret_cast<void*>(&ReadAtOnce);
        Field<void*>(g_steps[i][1], 0xB0) = reinterpret_cast<void*>(&ReadInJob);
        for (uint8_t* step : g_steps[i]) {
            Field<void*>(step, 0xC0) = g_components[i];
        }
    }
    Jump(g_base + 0x831870, reinterpret_cast<void*>(&FakeTerminal));
    Jump(g_base + 0x5249D0, reinterpret_cast<void*>(&FakeAttach));
    Jump(g_base + 0x156BA0, reinterpret_cast<void*>(&FakeWielder));
    Jump(g_base + 0x29B7F0, reinterpret_cast<void*>(&FakeUnlist));
    Jump(g_base + 0x228AD0, reinterpret_cast<void*>(&FakeFree));
    Jump(g_base + 0x4E2CC0, reinterpret_cast<void*>(&FakeComponent));
    Jump(g_base + 0x15F190, reinterpret_cast<void*>(&FakeExplode));
    Jump(g_base + 0x4DD4F0, reinterpret_cast<void*>(&FakeLock));
    Jump(g_base + 0x60BA0, reinterpret_cast<void*>(&FakeGraphic));
    Jump(g_base + 0x51D2F0, reinterpret_cast<void*>(&FakeBone));
    Field<void*>(g_terminal, 4) = g_implementation;
    Field<void*>(g_implementation, 8) = g_playerProxy;
    Field<void*>(g_playerProxy, 0xC) = g_playerEntity;
    Field<void*>(g_pawn, 8) = g_playerProxy;
    Field<void*>(g_pawn, 0x10) = g_pawnData;
    Field<void*>(g_gunProxy, 0xC) = g_gunEntity;
    Field<void*>(g_equipment, 8) = g_gunProxy;
    Field<void*>(g_gun, 0x40) = g_equipment;
    Field<int32_t>(g_gun, 0x54) = 3;
    Jump(g_base + 0x48DD30, reinterpret_cast<void*>(&FakeCast));
    *At<void**>(0x1613D60) = g_system;
    *At<void**>(0x1606360) = g_timer;
    Field<void*>(g_system, 0x90) = g_world;
    Field<float>(g_world, 0x198) = 1.0f / 60.0f;
    Field<double>(g_timer, 0x50) = 1.0;
    Field<double>(g_timer, 0x38) = 0.005;
    Field<double>(g_timer, 0x40) = 0.016;
    Field<void*>(g_gun, 0x50) = g_properties;
    Field<uint32_t>(g_gun, 0x80) = 1;
    Field<uint32_t>(g_gun, 0x168) = 4;

    FCSE_PluginAPI api = {};
    api.apiVersion = FCSE_API_VERSION;
    api.Log = &LogFn;
    api.ResolveFrom = &ResolveFrom;
    api.FindPattern = &FindPattern;
    api.gameBuild = FCSE_GAME_BUILD_103_UPLAY;
    api.Hook = &HookFn;
    api.MidHook = &MidHookFn;
    api.RegisterSettings = &RegisterFn;
    assert(FCSE_Load(&api) && g_settings == 8 && g_mids.size() == 3);
    std::puts("load: ok");

    // The gauge's cue: the health bar's countdown, through the registry.
    alignas(4) uint8_t registry[0x10] = {}, hud[0x300] = {};
    assert(!Hud::Shown());
    *At<void**>(0x16454D0) = registry;
    assert(!Hud::Shown());
    Field<void*>(registry, 8) = hud + 0x74;
    assert(!Hud::Shown());
    Field<float>(hud, 0x298) = 3.0f;
    assert(Hud::Shown());
    std::puts("hud: ok");

    // The clock: slowed with the physics step, the look on real time, and all of it put back.
    Clock::SetSpeed(0.25f);
    assert(Field<double>(g_timer, 0x50) == 0.25 && std::fabs(Field<float>(g_world, 0x198) - 0.25f / 60.0f) < 1e-7f);
    At<void(__fastcall*)(uint8_t*, void*)>(0x143C40)(nullptr, nullptr);
    assert(std::fabs(g_lookSeconds - 0.016) < 1e-9 && std::fabs(Field<double>(g_timer, 0x38) - 0.005) < 1e-9);
    Clock::SetSpeed(1.0f);
    assert(Field<double>(g_timer, 0x50) == 1.0 && std::fabs(Field<float>(g_world, 0x198) - 1.0f / 60.0f) < 1e-9f);
    std::puts("clock: ok");

    // One with a place in the world, then the player's own gun.
    alignas(4) uint8_t source[0x40] = {};
    Sound::SetPitch(0.5f, 0.75f);
    for (const int32_t pitch : {0x8000, 0xC000}) {
        int32_t voice[8] = {};
        At<void(__cdecl*)(void*, int32_t*, int32_t)>(0xA66AA0)(source, voice, 0);
        assert(voice[0] == pitch);
        source[0x38] = 1;
    }
    // One with a buffer of its own is slowed once, whether its pitch was just worked out or it only moved.
    source[0x38] = 0;
    Field<int32_t>(source, 0x14) = 0x10000;
    const auto setRate = At<void(__fastcall*)(void*, void*, void*, void*, uint32_t)>(0xA4A180);
    setRate(nullptr, nullptr, nullptr, source, 48000);
    assert(g_bufferRate == 24000);
    At<void(__fastcall*)(void*, void*, void*, void*)>(0xA4A2A0)(nullptr, nullptr, nullptr, source);
    setRate(nullptr, nullptr, nullptr, source, 48000);
    assert(Field<int32_t>(source, 0x14) == 0x10000 && g_bufferRate == 24000);
    source[0x38] = 1;
    setRate(nullptr, nullptr, nullptr, source, 48000);
    assert(g_bufferRate == 36000);
    int32_t mixed[8] = {};
    At<void(__cdecl*)(void*, int32_t*, int32_t)>(0xA66AA0)(source, mixed, 0);
    assert(mixed[0] == 0xC000);
    std::puts("voice: ok");

    // Out of bullet time, and close up in it, a shot is the engine's own.
    Frame(0.01f);
    g_scene = {Target(30.0f)};
    Fire();
    assert(g_applied.size() == 1 && g_applied[0].hits == 1 && g_applied[0].effects && g_traces.empty());
    Rounds::SetFlying(true);
    Reset();
    g_scene = {Target(2.0f)};
    Fire();
    assert(g_applied.size() == 1 && g_applied[0].hits == 1);

    // 30 m at 150 m/s: the shot at once with no hits, the impact after 0.2 s and no effects with it.
    Reset();
    g_scene = {Target(30.0f), Target(45.0f)};
    Fire();
    assert(g_applied.size() == 1 && g_applied[0].hits == 0 && g_applied[0].effects);
    assert(std::fabs(g_applied[0].length - 30.0f) < 1e-3f && g_traces.size() == 1);
    assert(g_traces[0].speed == 150.0f && std::fabs(g_traces[0].end[0] - 30.0f) < 1e-3f);
    assert(Field<uint32_t>(g_gun, 0x168) == 4);
    int frames = 0;
    for (; g_applied.size() == 1 && frames < 100; frames++) {
        Frame(0.01f);
    }
    assert(frames >= 19 && frames <= 21 && g_applied.size() == 2);
    assert(g_applied[1].hits == 2 && !g_applied[1].effects && g_applied[1].length == 300.0f);
    Frame(1.0f);
    assert(g_applied.size() == 2);
    std::puts("flight: ok");

    // The target steps aside: the round goes on to the wall behind, with a tracer the rest of the way.
    Reset();
    Fire();
    Frame(0.1f);
    g_scene = {Target(45.0f)};
    Frame(0.09f);
    Frame(0.05f);
    assert(g_applied.size() == 1 && g_traces.size() == 2 && std::fabs(g_traces[1].end[0] - 45.0f) < 1e-3f);
    Frame(0.1f);
    assert(g_applied.size() == 2 && g_applied[1].hits == 1 && g_applied[1].first == 45.0f);

    // Someone steps in behind the round, and is not hit; paused, nothing moves.
    Reset();
    Fire();
    Frame(0.2f);
    g_scene = {Target(10.0f)};
    Frame(0.0f);
    Frame(5.0f);
    assert(g_applied.size() == 1);
    std::puts("dodge: ok");

    // The gun goes as its first round lands: the second goes with it.
    Reset();
    g_scene = {Target(30.0f)};
    Fire();
    Fire();
    g_dieOnImpact = true;
    Frame(0.3f);
    Frame(0.3f);
    assert(g_applied.size() == 3);
    std::puts("gun destroyed: ok");

    // The player at twice the world's time: their entity alone gets more seconds, they walk twice as fast
    // without speeding up quicker each frame, and their rounds fly twice as fast, from the muzzle.
    const auto updateEntities = At<void(__fastcall*)(void*, void*, float, uint32_t)>(0x4E7480);
    updateEntities(nullptr, nullptr, 0.01f, 0);
    assert(std::fabs(g_given[0] - 0.01f) < 1e-6f && std::fabs(g_given[1] - 0.01f) < 1e-6f);
    Player::SetRate(2.0f);
    updateEntities(nullptr, nullptr, 0.01f, 0);
    assert(std::fabs(g_given[0] - 0.01f) < 1e-6f && std::fabs(g_given[1] - 0.02f) < 1e-6f);
    // So far one frame at the clock's nought. The world's clock and the player's from here on.
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    float& clock = Field<float>(g_animation, 0x10);
    const auto frame = [&] {
        clock += 0.01f;
        for (const uint32_t half : {0u, 1u}) {
            updateEntities(nullptr, nullptr, 0.01f, half);
        }
    };
    for (int i = 0; i < 10; i++) {
        frame();
    }
    // The world's own is left as it was, and the player's is twice as far, in both kinds of step.
    assert(same(clock, 0.10f) && same(g_read[0][0], 0.10f) && same(g_read[0][1], 0.10f));
    assert(same(g_read[1][0], 0.21f) && same(g_read[1][1], 0.21f));
    // So does anything else that asks in the player's update, and in no one else's.
    assert(same(g_bare[0], 0.10f) && same(g_bare[1], 0.21f));
    // The last clip asked for was of the world's, from within the player's update.
    assert(same(g_entryRead, 0.10f));
    // Back at one speed the player's keeps its lead, and a clip asked for outside the update is timed by it.
    Player::SetRate(1.0f);
    frame();
    assert(same(g_read[0][0], 0.11f) && same(g_read[1][0], 0.22f));
    assert(At<uint32_t(__fastcall*)(void*, void*, uint32_t, uint32_t)>(0x5178E0)(g_components[1], nullptr, 0, 0) == 7);
    assert(same(g_entryRead, 0.22f) && same(clock, 0.11f));
    // Paired with one that has no lead, as a gun just made is: both go by the player's from the start.
    const auto pair = At<uint32_t(__fastcall*)(void*, void*, uint32_t, void*, uint32_t, uint32_t)>(0x521EB0);
    const auto ask = [](void* component) {
        At<uint32_t(__fastcall*)(void*, void*, uint32_t, uint32_t)>(0x5178E0)(component, nullptr, 0, 0);
        return g_entryRead;
    };
    alignas(4) uint8_t gun[0x20];
    assert(pair(gun, nullptr, 0, g_components[1], 0, 0) == 9 && same(g_entryRead, 0.22f) && same(clock, 0.11f));
    // It keeps up through bullet time though it is not updated once, as one put away is not.
    Player::SetRate(2.0f);
    frame();
    assert(same(g_read[1][0], 0.24f) && same(ask(gun), 0.24f) && same(ask(g_components[0]), 0.12f));
    // One the player no longer has keeps its lead, and gains no more.
    assert(pair(g_components[0], nullptr, 0, g_components[1], 0, 0) == 9 && same(g_entryRead, 0.24f));
    frame();
    frame();
    assert(same(g_read[1][0], 0.28f) && same(g_read[0][0] - clock, 0.12f) && same(clock, 0.14f));
    Player::SetRate(2.0f);
    // An item put in the player's hands goes by their clock from its first clip, and still does when it is
    // updated apart from them; in another's hands, it gains no more.
    const auto handItem = At<void(__cdecl*)(const uint8_t*, void*, void*, void*, void*)>(0x13B5B0);
    alignas(4) uint8_t step[0x100] = {}, stranger[0x40] = {};
    Field<void*>(step, 0xA0) = reinterpret_cast<void*>(&ReadAtOnce);
    Field<void*>(step, 0xC0) = g_item;
    const auto update = [&] {
        At<void(__fastcall*)(uint8_t*, void*, float, uint32_t)>(0x5177B0)(step + 0x90, nullptr, 0.01f, 0);
        return g_read[0][0];
    };
    Field<void*>(stranger, 8) = g_gunProxy;
    handItem(stranger, nullptr, nullptr, nullptr, nullptr);
    assert(same(g_entryRead, clock));
    handItem(g_pawn, nullptr, nullptr, nullptr, nullptr);
    assert(g_entryRead > clock + 0.1f && same(g_entryRead, ask(g_components[1])) && same(update(), g_entryRead));
    frame();
    assert(same(update(), g_read[1][0]) && same(g_read[1][0], ask(g_components[1])));
    handItem(stranger, nullptr, nullptr, nullptr, nullptr);
    const float left = g_entryRead - clock;
    frame();
    assert(same(update() - clock, left));
    // A door the player opens is stepped in its own update, by the clock its clip was started by: theirs. One
    // someone else opens goes by the world's, though it is attached to the player too, before them or after,
    // as a guard's is that is opened for the player. The same whichever way its clip is asked for.
    Field<void*>(step, 0xC0) = g_doorComponent;
    const auto attach = [](void* to) {
        Field<void*>(g_doorProxy, 0xC) = g_door;
        At<void(__fastcall*)(void*, void*, const void*, void*, uint32_t, const void*, const void*, uint32_t)>(0x5249D0)(
            to, nullptr, nullptr, g_doorProxy, 0, nullptr, nullptr, 0);
    };
    for (const bool cued : {false, true}) {
        const auto drive = [&](void* by) {
            g_driver = by;
            Field<void*>(g_driverProxy, 0xC) = g_driverEntity;
            if (cued) {
                At<void(__fastcall*)(void*, void*, void*, uint32_t)>(0x517400)(g_doorComponent, nullptr, g_driverProxy, 0);
            } else {
                At<void(__fastcall*)(void*, void*, void*, uint32_t, uint32_t)>(0x517160)(g_doorComponent, nullptr,
                                                                                        g_driverProxy, 0, 0);
            }
            return g_entryRead;
        };
        attach(g_components[1]);
        assert(same(drive(g_components[1]), ask(g_components[1])) && same(update(), g_entryRead) &&
               update() > clock + 0.1f);
        frame();
        assert(same(update(), ask(g_components[1])));
        attach(stranger);
        attach(g_components[1]);
        assert(same(drive(stranger), clock) && same(update(), clock));
        attach(g_components[1]);
        assert(same(update(), clock));
        frame();
        assert(same(update(), clock));
    }
    // Riding, the player is updated as a part of the car: they and their gun go by their own time, and the car
    // and who sits beside them by the world's.
    frame();
    alignas(4) uint8_t car[0x100] = {}, passenger[0x100] = {}, part[8] = {}, hierarchy[0x40] = {}, kind = 0;
    uint8_t* carried[] = {g_gunProxy};
    Field<void*>(g_gunProxy, 0xC) = g_gunEntity;
    Field<void*>(hierarchy, 0x2C) = carried;
    Field<uint32_t>(hierarchy, 0x30) = 1;
    Field<void*>(g_playerEntity, 0x78) = hierarchy;
    Field<void*>(g_playerEntity, 0xC8) = car;
    for (uint8_t* entity : {car, passenger, g_playerEntity, g_gunEntity}) {
        Field<void*>(entity, 4) = &kind;
    }
    const uint8_t* tasks[] = {car + 4, part, g_playerEntity + 4, part, g_gunEntity + 4, part, passenger + 4, nullptr};
    Field<void*>(car, 0xAC) = Field<void*>(car, 0xB8) = tasks;
    g_entities[1][0] = car;
    g_entities[1][1] = reinterpret_cast<const uint8_t*>(tasks);
    const float ahead = ask(g_components[1]) - clock, others = g_read[0][0] - clock;
    frame();
    for (int task = 0; task < 7; task++) {
        assert(same(g_tasksGiven[task], task >= 2 && task < 6 ? 0.02f : 0.01f));
    }
    assert(same(g_read[1][0] - clock, ahead + 0.01f) && same(ask(gun), g_read[1][0]));
    assert(same(g_read[0][0] - clock, others));
    Field<void*>(g_playerEntity, 0xC8) = g_playerEntity;
    g_entities[1][0] = g_playerEntity;
    g_entities[1][1] = nullptr;
    frame();
    assert(same(g_given[1], 0.02f) && same(g_read[1][0] - clock, ahead + 0.02f));
    // The held weapon's pose keeps the time of the arms it is laid over, and another's the world's.
    for (const auto& [rva, component] : {std::pair{0x603C0u, 0x28}, std::pair{0x60420u, 0xB8}}) {
        alignas(4) uint8_t pose[0x100] = {};
        const auto run = At<void(__fastcall*)(uint8_t*, void*, float, uint32_t)>(rva);
        Field<void*>(pose, component) = g_components[1];
        run(pose, nullptr, 0.01f, 0);
        assert(same(g_entryRead, ask(g_components[1])) && g_entryRead > clock + 0.1f);
        Field<void*>(pose, component) = pose;
        run(pose, nullptr, 0.01f, 0);
        assert(same(g_entryRead, clock));
    }
    std::puts("animation: ok");
    alignas(4) uint8_t listener[0x30] = {};
    Field<void*>(listener, 0x20) = g_pawn;
    const auto updateSpeed = At<void(__fastcall*)(uint8_t*, void*)>(0x143DE0);
    const float& speed = Field<float>(g_pawnData, 0x1F0);
    updateSpeed(listener, nullptr);
    assert(speed == 2.0f);
    updateSpeed(listener, nullptr);
    assert(speed == 4.0f);
    // The animation is told the speed without the hurry, for the player alone, and the speed is left as it was.
    alignas(16) uint8_t beautifier[0x20] = {}, otherPawn[0x40] = {}, otherData[0x400] = {};
    Field<uint8_t*>(otherPawn, 0x10) = otherData;
    Field<float>(g_pawnData, 0x380) = Field<float>(otherData, 0x380) = 4.0f;
    for (const uint32_t animate : {0x9F2B0u, 0xAC190u}) {
        Field<uint8_t*>(beautifier, 0x10) = g_pawn;
        At<void(__fastcall*)(uint8_t*, void*, float)>(animate)(beautifier, nullptr, 0.1f);
        assert(g_animated == 2.0f && Field<float>(g_pawnData, 0x380) == 4.0f);
        Field<uint8_t*>(beautifier, 0x10) = otherPawn;
        At<void(__fastcall*)(uint8_t*, void*, float)>(animate)(beautifier, nullptr, 0.1f);
        assert(g_animated == 4.0f);
    }
    Player::SetRate(1.0f);
    updateSpeed(listener, nullptr);
    assert(speed == 3.0f);
    Player::SetRate(2.0f);
    g_dieOnImpact = false;
    g_playersGun = true;
    Reset();
    Fire();
    assert(g_traces.size() == 1 && g_traces[0].speed == 300.0f && g_traces[0].start[1] == -0.5f);
    Frame(0.11f);
    assert(g_applied.size() == 2);
    g_playersGun = false;
    Reset();
    Fire();
    assert(g_traces[0].speed == 150.0f);
    Frame(0.11f);
    assert(g_applied.size() == 1);
    std::puts("player: ok");

    // A grenade crossing 15 m out is set off by the player's round, which ends there, and by no one else's, nor
    // in a hand, nor lying still; and it is let go of after.
    const auto toss = [&](bool players, bool held, float metres, float above = 0.0f) {
        Frame(1.0f);
        Field<int32_t>(g_grenadeProxy, 8) = 0;
        Field<void*>(g_grenadeProxy, 0xC) = g_grenade;
        Field<void*>(g_grenade, 0xC8) = held ? g_playerEntity : g_grenade;
        Field<bool>(g_explosive, 0x155) = false;
        g_unlisted = g_freed = 0;
        uint8_t* made = nullptr;
        assert(At<uint8_t**(__fastcall*)(void*, void*, uint8_t**)>(0x1AABE0)(nullptr, nullptr, &made) == &made);
        assert(Field<int32_t>(g_grenadeProxy, 8) == 2);
        g_playersGun = players;
        Reset();
        g_scene = {Target(30.0f)};
        float* place = &Field<float>(g_grenade, 0x60);
        place[0] = 15.0f;
        place[1] = -4.0f * metres;
        place[2] = above;
        Frame(0.0125f);
        Fire();
        for (int i = 0; i < 20; i++) {
            place[1] += metres;
            Frame(0.0125f);
        }
        const bool set = Field<bool>(g_explosive, 0x155);
        assert(g_applied.size() == (set ? 1u : 2u));
        // The engine lets go of it, and then the entity goes. Whoever is last to let go frees it: the engine
        // when it went off, as the plugin had no more use for it.
        --Field<int32_t>(g_grenadeProxy, 8);
        Field<void*>(g_grenadeProxy, 0xC) = nullptr;
        Frame(0.0125f);
        assert(Field<int32_t>(g_grenadeProxy, 8) == 0 && g_unlisted == !set && g_freed == !set);
        return set;
    };
    assert(toss(true, false, 0.05f) && !toss(false, false, 0.05f) && !toss(true, true, 0.05f));
    assert(!toss(true, false, 0.0f) && !toss(true, false, 0.05f, 0.5f));
    std::puts("thrown: ok");
}
