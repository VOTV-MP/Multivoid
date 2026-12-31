// coop/creatures/gray_host.h -- the Grays' controller (grayEventController_C, the graysforest event) and the other players.
//
// The controller runs on the host alone (coop/world/spawn_authority). Two of its acts reach every player:
//   - the touch: a body that takes a Gray has the controller's Despawn knock down lib.getMainPlayer, player 0. For the span
//     of that touch the controller is served the guest whose body it was (coop/creatures/served_player), and its punch on
//     the puppet is delivered to that guest (coop/creatures/creature_hit, coop/player/player_damage);
//   - the lock: its begin sets the story ATV's `zapped` and its end clears it. Each writes the host's copy, so each is
//     published as the ATV's state (coop/interactables/atv_host_sync), which a joiner gets too.
// Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::gray_host {

// Store the session and take the watches, once.
void Install(coop::net::Session* session);

// HOST: whether `actor` is the Grays' controller: its one player-0 read is the body it knocks down.
bool IsController(void* actor);

}  // namespace coop::gray_host
