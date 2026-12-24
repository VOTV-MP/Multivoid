// ue_wrap/core/world_tick.h -- a detour of the world's tick, UWorld::Tick, on which the mod's frame hangs: one
// function called after the engine's own tick of the game's world, and a second pair, before and after, for a dev
// probe. Engine wrapper only: what is done there is the caller's.

#pragma once

namespace ue_wrap::world_tick {

// Run on the game thread after the engine's tick of the game's world, under an SEH firewall.
using FrameFn = void (*)();

// The dev probe's, around the frame: each under a firewall of its own.
using BeforeFn = void (*)(void* world, float deltaSeconds);
using AfterFn = void (*)(void* world, float deltaSeconds);

// Finds UWorld::Tick (sdk_profile.h kSigWorldTickBody) and detours it, inert: until Arm the engine's function runs
// alone. The entry may be the function's own or a jump another mod laid before us, which our relay runs on. At the
// loader's call, beside ProcessEvent's patch (game_thread::Patch). Idempotent; false, with one error line saying why,
// when the function is not found, begins with anything else or could not be hooked.
bool Patch();
bool IsPatched();

// Calls `frame` after each tick of the game's world: the world the game instance says is its own, or any world while
// there is no instance or it names none. A tick made from inside one runs the engine's function only. False when
// nothing was patched.
bool Arm(FrameFn frame);

// The engine's function runs alone again; the patch stays.
void Disarm();

// Whether the game thread is inside a tick of the game's world, the functions after it included.
bool InTick();

// Fills the dev probe's pair once: `before` runs ahead of the engine's tick, `after` behind the frame's function.
// False when nothing was patched.
bool SetProbe(BeforeFn before, AfterFn after);

// Lays our hook over a jump on functions of our own, in each form Patch accepts, and calls through it. Boot only.
bool RunSelftest();

}  // namespace ue_wrap::world_tick
