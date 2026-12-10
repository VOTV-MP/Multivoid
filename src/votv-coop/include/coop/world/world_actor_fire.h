// coop/world/world_actor_fire.h -- the birth tail of a ground fire (fire_C) on the world-actor lane.
//
// 0.9.0n fire_C lights itself at its BeginPlay: its Box is set to `boxExtent`, and its flammable is made with `FireSize` and `EffectRate`
// and lit with `Fuel`, then the actor destroys itself when the flammable goes out. The spawners (a bomb bottle's break, a lit
// cigarette in a bed) set those vars between the deferred begin and the finish, so a mirror born with the class defaults would be a
// small flame in a big pool. The spawn's birth blob (coop/net/protocol.h, WorldActorSpawnPayload::birth) carries what the host's
// copy was made with, five floats, and the client sets them on its copy between its own begin and finish. The fuel is not carried:
// the copy's burn is cancelled (coop/props/prop_act_fire), and the host's destroy ends it. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::world_actor_fire {

// The blob: the box extent (X, Y, Z), then the fire's size and its effect rate, each a float.
inline constexpr size_t kBirthBytes = 5 * sizeof(float);

// Whether `cls` is the ground fire's class, by its name.
bool IsFireClass(void* cls);

// HOST: the fire's spawn vars into `out` (kBirthBytes). False when they did not read.
bool ReadBirth(void* actor, uint8_t* out);

// CLIENT: the blob onto the copy between its deferred begin and its finish. False when the length is not the blob's, a value is not a
// number in the bounds a fire has, or a var did not resolve; the copy is then born with the class defaults.
bool SeedBirth(void* actor, const uint8_t* blob, uint8_t len);

}  // namespace coop::world_actor_fire
