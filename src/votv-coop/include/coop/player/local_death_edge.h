// coop/player/local_death_edge.h -- the local player's death, announced once on its rising edge to the modules that must let go
// of something the player held: the seat of an ATV, for one. death_revive reads the edge from the pawn's dead flag and calls
// Announce; a listener only records or releases, it runs inside the death arm's tick. puppet_events is the same shape for a
// remote slot's life, read from its pose stream; the local player has no pose stream of its own to read. Game thread only.

#pragma once

namespace coop::local_death_edge {

using Fn = void (*)();

// Adds a listener once (the same function again is a no-op that answers true). False only for a null function.
bool Add(Fn fn);

// The local player's dead flag rose: every listener, in registration order.
void Announce();

}  // namespace coop::local_death_edge
