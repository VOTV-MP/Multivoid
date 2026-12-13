// ue_wrap/actors/ground_fire.h -- engine access for the ground fire (fire_C): the two values its spawner writes between
// BeginDeferredActorSpawnFromClass and FinishSpawningActor, `fuel` and `boxExtent`, which its BeginPlay hands to the
// flammable component it adds (fire_C's bytecode). No network logic: coop::bed_fire makes a client's bed fire on the host.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::ground_fire {

// A fire_C at `location` with `fuel` and `extent` written before its BeginPlay, as cig_C's spawn writes them. The new
// fire, or null. Game thread.
void* Spawn(const FVector& location, float fuel, const FVector& extent);

}  // namespace ue_wrap::ground_fire
