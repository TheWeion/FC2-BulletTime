#include "thrown.h"

#include "engine.h"

#include <algorithm>
#include <vector>

namespace {
    using BulletTime::Field;

    // CGadgetUseThrowStrategy's making of what it throws, on the throw or as it is taken in hand: writes a
    // reference to the new entity's proxy to `made`, and returns that.
    using SpawnFn = uint8_t**(__fastcall*)(void* strategy, void* unused, uint8_t** made);
    FCSE::Relocation<SpawnFn> g_spawn{FCSE::Uplay(0x001AABE0)};
    SpawnFn g_originalSpawn = nullptr;

    // A proxy: its count of references, and its entity, null once that is gone. One nobody refers to is
    // unlisted, then freed.
    using UnlistFn = void(__fastcall*)(uint8_t* proxy);
    using FreeFn = void(__cdecl*)(void* memory);
    FCSE::Relocation<UnlistFn> g_unlist{FCSE::Uplay(0x0029B7F0)};
    FCSE::Relocation<FreeFn> g_free{FCSE::Uplay(0x00228AD0)};
    constexpr ptrdiff_t kReferences = 0x08;
    constexpr ptrdiff_t kEntity = 0x0C;

    // An entity's place, once it is locked, and the outermost one it is carried by, itself if none.
    using LockFn = void(__fastcall*)(uint8_t* entity);
    FCSE::Relocation<LockFn> g_lock{FCSE::Uplay(0x004DD4F0)};
    constexpr ptrdiff_t kPlace = 0x60;
    constexpr ptrdiff_t kOutermost = 0xC8;

    // An entity's component of a class, here CExplosive's; its explosion, and whether it has had it.
    using ComponentFn = uint8_t*(__fastcall*)(uint8_t* entity, void* unused, const void* type);
    using ExplodeFn = void(__fastcall*)(uint8_t* explosive);
    FCSE::Relocation<ComponentFn> g_component{FCSE::Uplay(0x004E2CC0)};
    FCSE::Relocation<const void*> g_explosive{FCSE::Uplay(0x00FDF308)};
    FCSE::Relocation<ExplodeFn> g_explode{FCSE::Uplay(0x0015F190)};
    constexpr ptrdiff_t kExploded = 0x155;

    // How near a round must pass. A grenade is a few centimetres across, too little to ask of anyone.
    constexpr float kReach = 0.3f;
    // Metres in a second of game time; one slower is lying on the ground.
    constexpr float kInAir = 1.0f;

    struct Item {
        uint8_t* proxy;
        float was[3];
        float at[3];
        bool placed;
        bool inAir;
    };
    std::vector<Item> g_items;

    void Release(uint8_t* proxy) {
        if (--Field<int32_t>(proxy, kReferences) == 0) {
            g_unlist(proxy);
            g_free(proxy);
        }
    }

    uint8_t** __fastcall SpawnDetour(void* strategy, void* unused, uint8_t** made) {
        uint8_t** result = g_originalSpawn(strategy, unused, made);
        uint8_t* proxy = *made;
        if (proxy != nullptr && Field<void*>(proxy, kEntity) != nullptr &&
            std::none_of(g_items.begin(), g_items.end(), [&](const Item& item) { return item.proxy == proxy; })) {
            ++Field<int32_t>(proxy, kReferences);
            g_items.push_back({proxy, {}, {}, false, false});
        }
        return result;
    }

    // Its explosive, or null when it is gone, has gone off, or never had one.
    uint8_t* Explosive(const Item& item) {
        uint8_t* entity = Field<uint8_t*>(item.proxy, kEntity);
        if (entity == nullptr) {
            return nullptr;
        }
        g_lock(entity);
        uint8_t* explosive = g_component(entity, nullptr, g_explosive.get());
        return explosive != nullptr && !Field<bool>(explosive, kExploded) ? explosive : nullptr;
    }
}

bool BulletTime::Thrown::Install() {
    if (!g_unlist || !g_free || !g_lock || !g_component || !g_explosive || !g_explode ||
        !Hook(g_spawn, &SpawnDetour, &g_originalSpawn)) {
        FCSE::Logf("thrown: the throw was not found, so grenades cannot be shot in the air");
        return false;
    }
    return true;
}

void BulletTime::Thrown::Move(float seconds) {
    std::erase_if(g_items, [&](Item& item) {
        if (Explosive(item) == nullptr) {
            Release(item.proxy);
            return true;
        }
        const uint8_t* entity = Field<const uint8_t*>(item.proxy, kEntity);
        std::copy_n(item.at, 3, item.was);
        std::copy_n(&Field<float>(entity, kPlace), 3, item.at);
        const float moved = std::hypot(item.at[0] - item.was[0], item.at[1] - item.was[1], item.at[2] - item.was[2]);
        // One still in a hand moves with it.
        item.inAir = item.placed && Field<const uint8_t*>(entity, kOutermost) == entity && moved > kInAir * seconds;
        item.placed = true;
        return false;
    });
}

bool BulletTime::Thrown::SetOff(const float (&from)[3], const float (&to)[3]) {
    for (const Item& item : g_items) {
        if (!item.inAir || Nearest(from, to, item.was, item.at) > kReach) {
            continue;
        }
        if (uint8_t* explosive = Explosive(item)) {
            // Last, as what it blows up can change the list.
            g_explode(explosive);
            return true;
        }
    }
    return false;
}

void BulletTime::Thrown::Clear() {
    for (const Item& item : g_items) {
        Release(item.proxy);
    }
    g_items.clear();
}
