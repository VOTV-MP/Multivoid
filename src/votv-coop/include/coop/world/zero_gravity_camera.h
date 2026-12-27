// coop/world/zero_gravity_camera.h -- HOST: who answers for the camera when the zero gravity event reads it.
//
// The event's trigger (trigger_agrav_C) reads GameplayStatics.GetPlayerCameraManager for player 0 where it means a
// player. Its gaher takes the props round that camera: the event starts for any player's body in the trigger's box, so
// with the host's outside it the puppet of a guest inside it answers. Its photoTaken judges that camera against the
// ship: for a guest's photo that guest's puppet answers, around this machine's own call. One post hook on the native,
// armed for the one run of the script each is meant for. Game thread.

#pragma once

namespace coop::zero_gravity_camera {

// Patches the native, disarmed. Any number of times; a refusal is said once and not retried.
void Install();

// The event `trigger` is about to gather: its gaher's camera read is answered with the circle's choice.
void ArmForGather(void* trigger);

// The trigger's graph, run by a call of the caller's own, is answered with `body`. False when the read cannot be
// answered: such a call would judge the host's camera.
bool ArmForPhoto(void* trigger, void* body);

// Disarmed, whatever came. Nothing while not armed.
void Disarm();

}  // namespace coop::zero_gravity_camera
