// Reading the engine's objects, and hooking its functions through FCSE.
#pragma once

#include "fcse_api.h"

#include <cstddef>
#include <cstdint>

namespace BulletTime {

// The field of type T at `offset` into an engine object.
template <class T>
T& Field(const void* object, ptrdiff_t offset) {
    return *reinterpret_cast<T*>(const_cast<uint8_t*>(static_cast<const uint8_t*>(object)) + offset);
}

// Detours the function at `target`; false, and logged by FCSE, when it cannot. An engine __thiscall is
// spelled __fastcall with an unused second argument, which a free function can be.
template <class Fn>
bool Hook(const FCSE::Relocation<Fn>& target, Fn detour, Fn* original) {
    return target && FCSE::ApiPointer()->Hook(reinterpret_cast<void*>(target.address()),
                                              reinterpret_cast<void*>(detour),
                                              reinterpret_cast<void**>(original));
}

}
