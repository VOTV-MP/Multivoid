// ue_wrap/devices/atv_rig.h -- an ATV_C put somewhere as a whole: its four physics bodies (the root mesh, `frontWheel_R`,
// `frontWheel_L`, `backWheelRoot`) placed and given their motion together. Engine access only, no coop state. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::atv_rig {

// The root at `loc` and `rot`, and each wheel body where it lies about the root now, by the game's own pair for it:
// ATV_C::vehicleGetParts read and ATV_C::teleportVehicleAdvanced written, in this one call on this one rig. So the shape is always
// this rig's own, turned whole with its root; a pose another machine sent gives the root's place alone. A bare SetActorLocation
// moves the root alone. The game's shorter teleportVehicle puts the wheels at their axles, as if no weight lay on the suspension:
// the body of a parked ATV then drops 21 cm and takes a second to rise. Only a wheel off its suspension (60 cm or more from its
// axle: caught under something) goes to its axle, or it would be put back just as caught. Every body keeps its velocity; follow
// it with SetRigVelocity. False on null, a function that does not resolve or dispatch, or a part that does not read.
// `axleToBrake` turns the rear axle to the one angle the brake holds it at (ATV_C::setBrake limits its turn to a degree about the
// pose of `backWheels`). A braked rig put down with its axle at any other angle rolls until it is there, up to half a turn of its wheels.
bool TeleportRig(void* atv, const FVector& loc, const FRotator& rot, bool axleToBrake = false);

// The linear (cm/s) and angular (deg/s) velocity of all four bodies, so none drags the others by the motion it had before. False
// when a body or its write is missing.
bool SetRigVelocity(void* atv, const FVector& lin, const FVector& ang);

}  // namespace ue_wrap::atv_rig
