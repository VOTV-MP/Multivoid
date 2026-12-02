// ue_wrap/actors/generator_portable.h -- engine access for the portable generator (prop_generatorP_C, a prop_C; not the
// base's transformer station, generator_C). Principle-7 engine-wrapper layer: no network or coop state.
//
// The generator keeps `fuel` (0..100) and `isActive`. A gas can adds fuel through its gascanFuel (or a can lying in its
// fuelIn box), both ending in fuelup; the use box's action 8 runs tryActivate, which toggles `isActive` only while there is
// fuel; activateOutlets powers its two sockets from `isActive` and runs at every change (a press, the tick's switch-off at
// fuel 0, its begin-play); its tick burns `fuel` by the frame's seconds over 40 while it runs. `isActive` is a packed bool,
// read and written through its mask. A Blueprint class dies with the world that loaded it, so the class is known here by
// its name and the layout is read off the live class.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ue_wrap::generator_portable {

// The tank's ceiling: a can's fuel is asked for at most the room under it.
inline constexpr float kMaxFuel = 100.f;

// The use box's action that runs tryActivate.
inline constexpr uint8_t kStartAction = 8;

// True iff `obj` is a prop_generatorP_C or a subclass, once the class is loaded. Game thread.
bool IsGenerator(void* obj);

// Every live generator of the world (not the class default object), in no particular order, handed to `fn`; returns the
// count. The callback must not create or destroy objects. Game thread.
size_t ForEachGenerator(void (*fn)(void* ctx, void* generator), void* ctx);

// The generator's prop key, the cross-peer id of this machine; empty for an unkeyed generator, a null `generator`, or the
// key `None`. Game thread.
std::wstring KeyOf(void* generator);

// The generator's fuel and whether it runs. False, with the outs untouched, for anything that is not a live generator or
// when the layout does not resolve. Game thread.
bool Read(void* generator, float& fuel, bool& active);

// Direct writes of the two fields; the game's own bodies are not run (a writer that wants the sockets repainted calls
// CallActivateOutlets after a change of `isActive`). False as Read. Game thread.
bool WriteFuel(void* generator, float fuel);
bool WriteActive(void* generator, bool active);

// The generator's own tryActivate and activateOutlets. False when it did not resolve or run. Game thread.
bool CallTryActivate(void* generator);
bool CallActivateOutlets(void* generator);

// A player's press of the switch as the game runs it: actionOptionIndex(player, a hit naming the `use` box, 8). False when
// the generator has no use box or the call did not run. Game thread.
bool CallPress(void* generator, void* player);

}  // namespace ue_wrap::generator_portable
