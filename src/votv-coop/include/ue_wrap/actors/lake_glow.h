// ue_wrap/actors/lake_glow.h -- engine access for the lake glow event (lakeglow_C), the gamemode's event_lakeglow.
//
// The gamemode's ticker_lakemonsert rolls it: on a full-moon night from day 7 a 25% roll calls SetActive(true), and a
// later roll outside those hours SetActive(false). SetActive writes `isActive` and turns on the mist, the beam, the
// glow, the splash and the pulling box's collision (lakeglow_C's bytecode). Identity is the placed actor's
// level-export name. No network logic: coop::interactable_sync's lake glow channel drives the mirror through here.

#pragma once

#include <cstdint>
#include <string>

namespace ue_wrap::lake_glow {

// Resolve lakeglow_C, its `isActive` and its SetActive. Idempotent; retried until the class is loaded. Game thread.
bool EnsureResolved();

// 1 once the class has resolved, else 0: the scan hub takes the lane's verdicts again when it moves.
uint64_t ResolvedCount();

// True iff `obj` is a lakeglow_C.
bool IsLakeGlow(void* obj);

// The cross-peer identity: the level-export actor name. Empty on failure.
std::wstring GetNameKey(void* actor);

// The glow's `isActive`. False if unresolved or not a lake glow.
bool TryReadActive(void* actor, bool& out);

// The glow's own SetActive(activate). False when it did not run. Game thread.
bool ApplyActive(void* actor, bool on);

}  // namespace ue_wrap::lake_glow
