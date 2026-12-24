// coop/interactables/world_repair.h -- the settings screen's repair of the whole saved world, in a co-op game: the
// respawn of the satellite servers and the two deletes, of ERROR props and of unfinished custom walls.
//
// They act on the host's saved world at once, as saving and loading do, so they are the host's. The script gate watches
// the three bodies by name (ui_settings_C's deleteErrors and deleteWalls, and dish_C's respawnServer, which the server
// button calls on every dish): a connected client's call is refused, with one line for all the calls refused in one frame
// of the game; the hint feed shows a refusal repeated within seconds once. Everywhere else the game's own body runs, a
// host with no guest and single player included. A respawn moves the remade boxes' upgrade levels with no verb of theirs
// to tell it, so the host marks the upgrade lane due (coop/interactables/server_upgrade_sync); what else a remade box
// changes, the state and disc lanes poll. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::world_repair {

// Cache the session and register the three watches (each once; a refusal by the gate is said once).
void Install(coop::net::Session* session);

// Teardown: the counts and the session. The watches stay, and pass every call without a client session.
void OnDisconnect();

// The three verbs, as the counts are indexed.
enum class Verb : uint8_t { RespawnServer, DeleteErrors, DeleteWalls, kCount };

// [dev] What this client refused this session, by verb: the calls, and the lines told for them, each under the verb of
// the call that told it.
struct Counts {
    uint64_t refused[static_cast<int>(Verb::kCount)] = {};
    uint64_t lines[static_cast<int>(Verb::kCount)] = {};
};
Counts LaneCounts();

}  // namespace coop::world_repair
