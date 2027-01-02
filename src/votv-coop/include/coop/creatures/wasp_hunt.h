// coop/creatures/wasp_hunt.h -- a woken wasp nest swarms at whoever stands by it, and its swarm flies at that player.
//
// A woken nest (prop_waspnest_C) bears a swarm each few seconds while GetPlayerCharacter(0) is within 50 m of it, and a
// swarm (waspSwarm_C) flies at GetPlayerCharacter(0) on each tick. Both run on the host alone: a guest's nest loop is
// refused (coop/props/prop_act_nest) and a swarm's copy only follows the host's (coop/world/world_actor_sync). So both read
// the host's player, and a guest beside a nest met no swarm unless the host was there too. HOST: each read answers the
// living player nearest the nest, or the swarm (coop/creatures/served_player's nearest record, measured from the actor).
// The sting is not sent: a swarm's sphere stings the player of the machine it runs on, the copy's as the host's, so a
// guest's own hazmat suit and water count for it. But a swarm lives the seconds its nest gave it before its begin play, and
// a copy born with the class's own one second was gone before it arrived: the birth carries them.
// Nothing is polled: a nest is met as its own loop looks for a player, a swarm as the host enrols it. Game thread.

#pragma once

#include <cstdint>

namespace coop::wasp_hunt {

inline constexpr const wchar_t* kSwarmClass = L"waspSwarm_C";

// HOST: `nest`'s loop is about to look for a player. Nothing on a client. From prop_act_nest's graph watch.
void OnNestLooks(void* nest);

// HOST: the world actor lane enrolled `swarm`, a live waspSwarm_C.
void OnSwarmBorn(void* swarm);

// The seconds a swarm was given to live, as its world actor's birth content: kBirthBytes of them, read on the host. False when
// they do not read.
inline constexpr uint8_t kBirthBytes = sizeof(float);
bool ReadBirth(void* swarm, uint8_t* out);

// CLIENT: a copy given them, before its begin play. False, with nothing written, for bytes that are no such time.
bool SeedBirth(void* copy, const uint8_t* birth, uint8_t len);

// [dev] Count the looks of `nest` alone from now on, and how many there were: a world has awake nests of its own.
void DevCountLooksOf(void* nest);
uint32_t DevLooks();

}  // namespace coop::wasp_hunt
