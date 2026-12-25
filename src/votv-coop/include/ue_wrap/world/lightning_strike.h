// ue_wrap/world/lightning_strike.h -- a lightning strike's actor (lightningStrike_C) and the two gamemode switches its
// begin play reads before it acts on the world: debugLight_noEnvDamage (its crystals, the dish, the server box, the power
// breaks, the pole) and debugLight_noExplosion (its blast). That begin play reads both in the call itself; the cheat menu
// and the console toggle them, and no save holds them. Engine access only. Game thread.
#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::lightning_strike {

// Write both switches true on the running world's gamemode, so a strike that begins now is bolt, light, sound and flash
// only. False, with neither written, when there is no gamemode or a switch did not resolve.
bool SwitchOffWorldEffects();

// Where `strike` stands. False when it could not be read.
bool ReadLocation(void* strike, FVector& out);

}  // namespace ue_wrap::lightning_strike
