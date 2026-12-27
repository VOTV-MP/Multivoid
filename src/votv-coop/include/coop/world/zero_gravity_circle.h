// coop/world/zero_gravity_circle.h -- HOST: whose circle the zero gravity event gathers round.
//
// The event starts for any player's body in the trigger's box, a guest's puppet included, and its gaher then takes the
// props round player 0's camera: one read of GameplayStatics.GetPlayerCameraManager. With the host's player outside the
// box that read is answered with the puppet of a guest inside it. The seam is a post hook on the native, armed from the
// event's cloak to the answer, so for one run of the script. Game thread.

#pragma once

namespace coop::zero_gravity_circle {

// Patches the native, disarmed. Any number of times; a refusal is said once and not retried.
void Install();

// The event `trigger` is about to gather: its gaher's camera read is the one to answer.
void ArmForGather(void* trigger);

// Disarmed, whatever came. Nothing while not armed.
void Disarm();

}  // namespace coop::zero_gravity_circle
