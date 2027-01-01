// coop/world/world_actor_hexpillar.h -- the birth tail of a basalt pillar (hexpillar_C) on the world-actor lane.
//
// Its BeginPlay draws it at its growth, so the spawn's birth blob (coop/net/protocol.h, WorldActorSpawnPayload::birth)
// carries the growth, one float, and the client sets it on its copy between the deferred begin and the finish. What it
// grows afterwards is coop/world/hexpillar_sync's. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::world_actor_hexpillar {

inline constexpr size_t kBirthBytes = sizeof(float);  // the blob: the growth

// Whether `a` is a growth: the game's own begins at -0.002 and stops below 1, a step past it at most. False for a NaN.
bool IsGrowth(float a);

// HOST: the pillar's growth into `out` (kBirthBytes). False when it did not read.
bool ReadBirth(void* pillar, uint8_t* out);

// CLIENT: the blob onto the copy, between its deferred begin and its finish. False for a blob that is not a growth.
bool SeedBirth(void* pillar, const uint8_t* blob, uint8_t len);

}  // namespace coop::world_actor_hexpillar
