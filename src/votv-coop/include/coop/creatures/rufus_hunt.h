// coop/creatures/rufus_hunt.h -- the host's Rufus go for whoever is nearest (HOST).
//
// A goose plush that breaks bears a hundred Rufus (rufus_C; the big one, thiccfus_C, is its child). Each walks to player
// 0's camera, and its poll, 0.3 s apart, grabs the player it touches with a clear line to that camera: it then holds and
// hurts lib.getMainPlayer until that one reads dead. Left alone, one beside a guest would walk off to the host, or grab
// the host from wherever it touched the guest. Before its poll and each new walk this module picks its player and serves
// it that one (coop/creatures/served_player). A player it holds is kept to the end.
//
// The one picked is the nearest within its touch, alive or not, so it never grabs one player by touching another; with
// nobody that near, the nearest living player. With no guest connected nothing is picked and it plays as in single
// player. Coop layer; game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::rufus_hunt {

// Register the watch on the Rufus's graph and take the session. Idempotent; safe every tick.
void Install(coop::net::Session* session);

// Forget the Rufus that ended, and clear the death written on a body whose player lives again. Every pump tick; two
// compares with none.
void Tick();

// On LastPeerLeft the host keeps what its Rufus held, so one that held the leaver still ends.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// HOST: a Rufus's hurt reached `puppet`, the body of `slot`. Writes on the body whether its player is dead, which the
// Rufus reads to let go, and answers whether the hurt is to be sent. Game thread.
bool HurtReaches(void* puppet, unsigned char slot);

// [dev] The goose drill's counts, since the process started: the polls run by a Rufus that holds nobody, and the hurts
// on a guest's body that HurtReaches was asked about, the red arm's too. Game thread.
uint32_t IdlePolls();
uint32_t HurtsAsked();

}  // namespace coop::rufus_hunt
