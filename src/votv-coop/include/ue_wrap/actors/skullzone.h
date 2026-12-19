// ue_wrap/actors/skullzone.h -- the skull ritual's zone (skullzone_C): finding it, reading its state and running its two
// edges, Activate and bhole. coop/world/skullzone_sync makes them the host's. Engine-wrapper layer: no network or
// coop state. Game thread.
#pragma once

namespace ue_wrap::skullzone {

// The level's zone, or null.
void* Find();

// Whether `zone` is active (its `active` field), and whether its hell portal shows (`eff_hellportal` visible).
bool IsActive(void* zone);
bool PortalOpen(void* zone);

// The zone's own Activate and bhole. False when the function does not dispatch.
bool CallActivate(void* zone);
bool CallBhole(void* zone);

}  // namespace ue_wrap::skullzone
