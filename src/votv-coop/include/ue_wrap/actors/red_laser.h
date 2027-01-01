// ue_wrap/actors/red_laser.h -- the angry Easter bunny's laser (doohickeyLazer_red_C), and one of its shots shown with no
// laser. Engine-wrapper layer. Game thread.
//
// Each shot of the laser plays its own sound where it is, spawns its own beam emitter there and sets that emitter's
// point 3 to where its trace ended; `reflections` counts down from the class's default with each bounce.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::red_laser {

bool IsLaser(void* actor);
// Whether `laser` draws its first segment: its reflections still at its class's default.
bool FirstSegment(void* laser);
// One shot from `from` to `to`, as shoot() draws it: the class's own sound at `from` with its volume, pitch and the
// game's att_default, and its own beam emitter there. Loads the class when this process has not. False when an asset did
// not read or a call did not run. `worldContext` is any actor of the world.
bool Show(void* worldContext, const FVector& from, const FVector& to);

}  // namespace ue_wrap::red_laser
