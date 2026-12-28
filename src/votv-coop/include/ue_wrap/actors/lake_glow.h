// ue_wrap/actors/lake_glow.h -- engine access for the lake glow (lakeglow_C), the one the gamemode holds in `event_lakeglow`.
//
// Its SetActive writes `isActive` and turns on or off the mist, the loop, the splash, the light, the beam, the hole and the
// pulling box's collision; every writer of `isActive` goes through it. Engine-wrapper layer (principle 7): reflected reads
// and calls, with no gameplay, network or coop state. Game thread.

#pragma once

namespace ue_wrap::lake_glow {

// The glow the gamemode holds; null while there is no gamemode or it holds none.
void* Current();

// The glow's `isActive`; false, `on` untouched, when it does not read.
bool ReadActive(void* glow, bool& on);

// The glow's own SetActive(on). False when it did not run.
bool SetActive(void* glow, bool on);

}  // namespace ue_wrap::lake_glow
