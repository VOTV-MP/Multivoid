// ue_wrap/devices/atv_rig.h -- an ATV_C put somewhere as a whole: its four physics bodies (the root mesh, `frontWheel_R`,
// `frontWheel_L`, `backWheelRoot`) placed together. Engine access only, no coop state. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::atv_rig {

// The root at `loc` and `rot`, and each wheel body where it lies about the root now, by the game's own pair for it:
// ATV_C::vehicleGetParts read and ATV_C::teleportVehicleAdvanced written, in this one call on this one rig. So the shape is always
// this rig's own, turned whole with its root; a pose another machine sent gives the root's place alone. A bare SetActorLocation
// moves the root alone. The game's shorter teleportVehicle puts the wheels at their axles, as if no weight lay on the suspension:
// the body of a parked ATV then drops 21 cm and takes a second to rise. Only a wheel off its suspension (60 cm or more from its
// axle: caught under something) goes to its axle, or it would be put back just as caught. Every body keeps its velocity.
// False on null, a function that does not resolve or dispatch, or a part that does not read.
bool TeleportRig(void* atv, const FVector& loc, const FRotator& rot);

}  // namespace ue_wrap::atv_rig
