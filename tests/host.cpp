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
    alignas(16) uint8_t g_equipment[0x40], g_pawn[0x40], g_pawnData[0x200], g_playerEntity[0x40], g_gunEntity[0x40];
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
    // Walks a list of two entities as the engine's loop does, noting the seconds each is given.
    float g_given[2] = {};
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
        }
    }
    // Eases a metre a second toward 4.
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
        At<void(__fastcall*)(uint8_t*, void*, const uint8_t*)>(0x115680)(g_gun, nullptr, entry);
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
               {0x143DE0, reinterpret_cast<void*>(&FakeSpeed)}};
    Jump(g_base + 0x831870, reinterpret_cast<void*>(&FakeTerminal));
    Jump(g_base + 0x156BA0, reinterpret_cast<void*>(&FakeWielder));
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
    assert(FCSE_Load(&api) && g_settings == 8 && g_mids.size() == 2);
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
    alignas(4) uint8_t listener[0x30] = {};
    Field<void*>(listener, 0x20) = g_pawn;
    const auto updateSpeed = At<void(__fastcall*)(uint8_t*, void*)>(0x143DE0);
    const float& speed = Field<float>(g_pawnData, 0x1F0);
    updateSpeed(listener, nullptr);
    assert(speed == 2.0f);
    updateSpeed(listener, nullptr);
    assert(speed == 4.0f);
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
}
