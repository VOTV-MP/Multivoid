// coop/world/zero_gravity_camera.h -- HOST: who answers for the camera when the zero gravity event reads it.
//
// The event's trigger (trigger_agrav_C) reads GameplayStatics.GetPlayerCameraManager for player 0 where it means a
// player. Its gaher takes the props round that camera: the event starts for any player's body in the trigger's box, so
// with the host's outside it the puppet of a guest inside it answers. Its photoTaken judges that camera against the
// ship: for a guest's photo that guest's puppet answers for the place and the guest's own aim for the direction, around
// this machine's own call. Two post hooks on natives, armed for the one script run each is meant for. Game thread.

#pragma once

#include "ue_wrap/core/types.h"  // FVector

namespace coop::zero_gravity_camera {

// Patches the natives, disarmed. Any number of times; a refusal is said once and not retried.
void Install();

// The event `trigger` is about to gather: its gaher's camera read is answered with the circle's choice.
void ArmForGather(void* trigger);

// The trigger's graph, run by a call of the caller's own, is answered with `body`, facing along `aim` (a unit vector),
// until Disarm. False when the reads cannot be answered: such a call would judge the host's camera.
bool ArmForPhoto(void* trigger, void* body, const ue_wrap::FVector& aim);

// Disarmed, whatever came. Nothing while not armed.
void Disarm();

}  // namespace coop::zero_gravity_camera
