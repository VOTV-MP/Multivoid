// ue_wrap/core/world_tick.h -- a detour of the world's tick, UWorld::Tick, with a function called before it and one
// after for the mod, and a second such pair around them for a dev probe. Engine wrapper only: what is done there is the
// caller's. Nothing is installed until one of the two pairs is asked for.

#pragma once

namespace ue_wrap::world_tick {

// Both run on the game thread, each under an SEH firewall of its own. The engine's tick runs once, with its own
// arguments, whatever a function here does.
using BeforeFn = void (*)(void* world, float deltaSeconds);
using AfterFn = void (*)(void* world, float deltaSeconds);

// Finds UWorld::Tick (sdk_profile.h kSigWorldTickBody) and detours it, with these two functions in the mod's pair of
// slots. A pair is filled once: a later call of the same function changes nothing. False, with one error line at the
// first try, when the function is not found, does not begin as it should or could not be hooked. Both calls: from the
// harness's boot.
bool Install(BeforeFn before, AfterFn after);

// The same, into the dev probe's pair: `before` runs ahead of the mod's `before`, `after` behind the mod's `after`.
bool SetProbe(BeforeFn before, AfterFn after);

}  // namespace ue_wrap::world_tick
