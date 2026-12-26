// coop/world/storm_target.h -- one lightning roll, one player (HOST).
//
// The outside church's fireLightningAtPlayer puts a lightning analyzer around player 0, which sparks over the point and
// then strikes. Every machine has that church, so only the host's roll runs (coop/world/spawn_authority refuses a
// client's), and it is thrown around one player picked at random: the host's, or a guest's whose world is ready and
// whose puppet is posed. For a guest the church is recorded with coop/creatures/served_player for that one call, so its
// player-0 read answers the guest's puppet. The rate of strikes stays one world's, whatever the number of players.
// A player in a visited map (coop/player/level_visit) is not picked. The game leaves the world for such a map, so its
// church throws nothing then: a roll with every player in a visited map, a host alone in one too, is cancelled.

#pragma once

#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::storm_target {

// Store the session and register the watches, once. After served_player::Install. Game thread.
void Install(coop::net::Session* session);

// HOST: the slot a roll would be thrown around, asked now with no roll; none when no player is in the world. Game thread.
std::optional<uint8_t> PickSlot(const coop::net::Session& session);

// HOST, a drill's: the next roll is thrown around `slot` instead of a picked one. Game thread.
void DevForceNextPick(uint8_t slot);

// HOST, a drill's: how many rolls were cancelled because no player was in the world, since boot. Game thread.
uint32_t DevRollsCancelled();

// Session end. The record a roll made is served_player's to drop. Game thread.
void OnDisconnect();

}  // namespace coop::storm_target
