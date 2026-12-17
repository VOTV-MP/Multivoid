// ue_wrap/core/world_provider.h -- the slot through which the substrate reads the current world.
// The substrate's object-lifetime types (CachedObjRef, GcPin) and the class resolver need to ask
// which UWorld is running and which UWorld an object belongs to, but that answer is computed
// by the engine layer (ue_wrap/engine/world_identity), which itself stands on the substrate.
// Including it from here made a cycle; the engine layer instead fills this slot once, and the
// substrate reads through it and includes nothing of the engine's.
//
// The slot is a constant-initialized plain struct, zero before any dynamic initialization, and
// Set runs once from a static initializer at DLL load, before any thread exists, so no reader
// races the write. An unset slot answers fail-safe, "no world is known": Current null, WorldOf
// null, Generation 0, Degraded true (not the filler's own cold Degraded false / Generation 1;
// no reader can see either, the filler runs first). Thread semantics are the filler's own
// contract, documented on world_identity.

#pragma once

#include <cstdint>

namespace ue_wrap::world_provider {

struct Provider {
    void* (*current)();
    void* (*worldOf)(void* obj);
    uint32_t (*generation)();
    bool (*degraded)();
};

// Fill the slot. Called ONCE, by the static initializer of the filler, at DLL load: the struct is
// not atomic, so a second Set while readers run would race them. Never call it again.
void Set(const Provider& p);

// The UWorld the game is running, or null (unset slot, boot, mid-travel).
void* Current();
// The UWorld `obj` belongs to, or null (unset slot, or not world-scoped). `obj` must be fresh.
void* WorldOf(void* obj);
// Bumped when the current world changes; 0 when the slot is unset.
uint32_t Generation();
// True when the world cannot be named (unresolved lookups); true when the slot is unset.
bool Degraded();

}  // namespace ue_wrap::world_provider
