// ue_wrap/actors/skullzone.h -- the skull ritual's zone (skullzone_C): finding it, reading its state, running its edges
// (Activate, bhole, succIn) and ending it as its void timeline's finish does. coop/world/skullzone_sync makes them the
// host's. Engine-wrapper layer: no network or coop state. Game thread.
#pragma once

namespace ue_wrap::skullzone {

// The level's zone, or null.
void* Find();

// Whether `zone` is active (its `active` field), and whether its hell portal shows (`eff_hellportal` visible).
bool IsActive(void* zone);
bool PortalOpen(void* zone);

// The zone's own Activate, bhole and succIn (its void timeline jumps to 58 s). False when the function does not dispatch.
bool CallActivate(void* zone);
bool CallBhole(void* zone);
bool CallSuccIn(void* zone);

// What Activate gives the skulls it counts, given to every prop_sskull in the zone's Sphere, simulating or not: heavy,
// past interaction, and the two dampings. The number of skulls it reached.
int HoldSkulls(void* zone);

// The zone's `al` written to where its spiral ends (1.5): from there its tick only damps what its `damping` sphere
// holds. False when the field is not there.
bool SpendRamp(void* zone);

// The finish of the void timeline without what it bears: the zone gives its running event back, if the gamemode's list
// holds it, and is destroyed. False when the destroy did not run.
bool EndWithoutReward(void* zone);

}  // namespace ue_wrap::skullzone
