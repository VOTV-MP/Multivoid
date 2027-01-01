// ue_wrap/actors/stepper.h -- the footstep walker (stepper_C): the point its walk starts at. Engine-wrapper layer: no
// network or coop state. Game thread.
#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::stepper {

// The first point of `stepper`'s `walkPath`, which its trigger data saves. False when the path is empty or does not read,
// `out` then untouched.
bool PathStart(void* stepper, FVector& out);

}  // namespace ue_wrap::stepper
