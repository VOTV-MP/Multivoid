// coop/world/flesh_rain_sync.h -- the flesh rain is the host's roll, and it rains on every player.
//
// The day cycle rolls the rain on each machine's own hour pulse (ue_wrap/world/flesh_rain). A client refuses every rain its
// own game begins, and the host's rain is the one that falls.
// HOST: a rain's begin play sends EventCue kCueFleshRain to every world-ready client, and begins a rain for each who stands
// beyond 150 m (a rain's reach) of the host and of every client already rained on: its camera reads answer that client's
// puppet (coop/creatures/served_player), its 2D sounds are not heard on the host, its clumps cross on the clump lane
// (coop/props/clump_birth). A client who leaves, or a session that ends, ends its rains at once, the intro included, by the
// lane's own record, so nothing of one turns to the host's camera; a host alone has the game's own rain and no other.
// CLIENT: the cue begins a rain with no clumps, which plays the intro there: the event on, the sounds and the shake.
// Every rain this lane begins is kept out of the save; the host's own is the game's and is saved as the game saves it.
// A player who joins during a rain gets the cue at its world-ready edge. Its puppet's first pose (coop/player/puppet_events),
// which follows seconds later, is the event the host takes: while a rain of its own falls, a joiner with none begun for it,
// beyond reach of the host and of every guest rained on, gets one with the clumps the host's has left. A returning player is
// a new joiner. Game thread.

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
void Tick();                 // HOST: the rain of a joiner whose puppet was placed; a test of an empty set otherwise
void OnPeerLeft(int slot);   // HOST: the rains begun for the leaver end, with the session Disconnected too
void OnDisconnect();         // every rain still begun for a guest ends

uint32_t DevPlayed();   // [dev] the cues this client played, since the process began

}  // namespace coop::flesh_rain_sync
