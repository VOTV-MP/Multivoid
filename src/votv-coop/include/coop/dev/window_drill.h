// coop/dev/window_drill.h -- [dev] the bay window's draw stream, judged by what both peers' render targets hold
// (`[dev] window_drill=splotch|dab_held|client_cancel|gap|join` on BOTH peers; VOTVCOOP_WINDOW_DRILL; one host and one client, the peers'
// folder not needed: the words ride the drill marker). Every arm ends with the host's pixels against the client's:
// The arms (splotch, dab_held, client_cancel, gap, join) and their reds are described on the window_drill config row.
// The compare is exact: a client that skipped an echo after a foreign draw (a reorder) says INVALID, since the order differs by one step
// of 255 where two dabs overlap. Every verdict is decided by an event (a word on the ordered marker stream, or a counter at the moment
// it moves); a bound only says INVALID. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::window_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

// A session's end: the run is judged afresh in the next life.
void OnDisconnect();

}  // namespace coop::dev::window_drill
