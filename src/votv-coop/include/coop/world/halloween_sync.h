// coop/world/halloween_sync.h -- the Halloween mode's pumpkins and their count are the host's.
//
// In game mode 5 the gamemode's halloweenMaster_C mints a halloweenPumpkin_C at every pumpkin place when the game begins.
// A take (any action on it) counts it on the master, `addPumpkin`, and ends it; the thirteenth starts the zombie horde.
// Every machine minted, took and counted its own, so one player's takes were nothing to the others.
//   HOST: its pumpkins are world actors (coop/world/world_actor_sync), so each has an element id, a joiner's snapshot
//   carries those that are left, and an end reaches every copy. Each count goes to every client (kCuePumpkins).
//   CLIENT: what its own master mints ends at once. A take is cancelled and asked of the host by the pumpkin's element id
//   (PumpkinTakeAsk); the host judges the asker's body, reach and pace, and runs the pumpkin's own take. A client's
//   master runs its own addPumpkin at the host's count, for its hint and its laugh; at the last one it howls only, as the
//   horde is the host's.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
struct PumpkinTakeAskPayload;
}  // namespace coop::net

namespace coop::halloween_sync {

inline constexpr uint32_t kCuePumpkins = 179;  // x = the host's count after a take

// Every pump tick: the watches once, and after a mint the host's pumpkins enrolled or a client's own ended.
void Install(coop::net::Session* session);

// HOST: a client's take, its sender slot and length checked by the dispatcher.
void OnTakeAsk(coop::net::Session& session, const coop::net::PumpkinTakeAskPayload& p, uint8_t slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

}  // namespace coop::halloween_sync
