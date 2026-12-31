// coop/world/flesh_rain_sync.h -- the flesh rain is the host's roll, and it rains on every player.
//
// The day cycle rolls the rain on each machine's own hour pulse (ue_wrap/world/flesh_rain). A client refuses every rain its
// own game begins, a loaded one included, and the host's rain is the one that falls.
// HOST: a rain's begin play sends EventCue kCueFleshRain to every world-ready client, and begins a rain for each who stands
// beyond 150 m (a rain's reach) of the host and of every client already rained on: its camera reads answer that client's
// puppet (coop/creatures/served_player), its 2D sounds are not heard on the host, its clumps cross on the clump lane
// (coop/props/clump_birth). A client who leaves, or a session that ends, ends its rains at once, the intro included, by the
// lane's own record, so nothing of one turns to the host's camera; a host alone has the game's own rain and no other.
// CLIENT: the cue begins a rain with no clumps, which plays the intro there. This lane's rains are kept out of the save.
// While a rain of the host's own falls, one beyond reach of every player rained on gets a rain with the clumps it has left: a
// joiner at its puppet's first pose (its cue came at world-ready), the others at a guest's leave, and a guest back from a
// nightmare or a visited map, during which it is no place in this world (coop/player/puppet_hide), the host neither. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::flesh_rain_sync {

inline constexpr uint32_t kCueFleshRain = 163;  // no place: the intro plays at the receiver's own camera

void Install(coop::net::Session* session);
bool OnCue(const coop::net::EventCuePayload& p);
void SendJoin(int slot);     // HOST: a joiner whose world is ready
void Tick();                 // HOST: judges the slots marked at a join, a leave or a return; a test of an empty set otherwise
void OnPeerLeft(int slot);   // HOST: the rains begun for the leaver end, with the session Disconnected too
void OnDisconnect();         // every rain still begun for a guest ends

uint32_t DevPlayed();   // [dev] the cues this client played, since the process began

}  // namespace coop::flesh_rain_sync
