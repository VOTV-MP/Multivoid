// ue_wrap/core/world_tick.h -- a detour of the world's tick, UWorld::Tick, with one function called before it and one after.
// Engine wrapper only: what is done there is the caller's. Nothing is installed until Install is called.

#pragma once

namespace ue_wrap::world_tick {

// Both run on the game thread, each under an SEH firewall of its own. The engine's tick runs once, with its own
// arguments, whatever a function here does.
using BeforeFn = void (*)(void* world, float deltaSeconds);
using AfterFn = void (*)(void* world, float deltaSeconds);

// Finds UWorld::Tick (sdk_profile.h kSigWorldTickBody) and detours it. Once: a later call changes nothing and returns
// what the first returned. False, with one error line, when the function is not found, does not begin as it should or
// could not be hooked.
bool Install(BeforeFn before, AfterFn after);

}  // namespace ue_wrap::world_tick
