// coop/world/argy_spawner.h -- the shrimp ritual's spawner (NewBlueprint11_C) is the host's, for every player.
//
// The spawner's tick checks its five shrimp, the hour, that the middle one is not recently rendered and the distance
// from it to player 0 (GetPlayerCharacter), then spawns prop_argy facing that player, destroys the shrimp and itself, and
// plays teleport_cue. It ran on every peer for that peer's own player: a client spawned its own argy and destroyed its
// copies of the host's shrimp. Its tick is the host's (coop/world/spawn_authority refuses a client's), and here the host's
// reads of player 0 answer the player nearest the middle shrimp at each read (coop/creatures/served_player's nearest
// record), so a client at the ritual sets it off as the host would. The spawner is a level fixture, recorded when a
// client's world is ready; nothing polls it. The argy's birth and the destroys cross on the prop lanes. Game thread.
#pragma once

#include <cstdint>

#include "ue_wrap/core/types.h"

namespace coop::net { class Session; }

namespace coop::argy_spawner {

void Install(coop::net::Session* session);

// HOST: a client's world is ready: every spawner reads the player nearest its middle shrimp from now on.
void OnPeerWorldReady(uint8_t slot);

// The spot the ritual's middle shrimp must lie on, which the spawner measures its player from (the script's constant).
const ue_wrap::FVector& MiddleShrimp();

}  // namespace coop::argy_spawner
