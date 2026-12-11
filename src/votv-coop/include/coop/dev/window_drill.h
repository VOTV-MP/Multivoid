// coop/dev/window_drill.h -- [dev] the bay window's draw stream, judged by what both peers' render targets hold
// (`[dev] window_drill=splotch|dab_held|client_cancel|gap|join` on BOTH peers; VOTVCOOP_WINDOW_DRILL; one host and one client, the peers'
// folder not needed: the words ride the drill marker). Every arm ends with the host's pixels against the client's:
//   splotch -- the host's own dirtify draws three splotches; the client's window has the same pixels once its stream position equals
//   the host's (red window_stream_off: the host sends no draw, FAIL at the host once it says what it numbered and sent).
//   dab_held -- the client holds a sponge and dabs the window through the window's own cleanAtPoint three times: its own sponge's dab stays,
//   the host draws and numbers it, the client skips its echo, and the two windows hold the same pixels. A cancelled own dab is a FAIL.
//   client_cancel -- the client's own dirtify is refused (counted, its target unchanged), and its window still equals the host's.
//   gap -- the host leaves one draw out of the client's copy (window_drop_one), the client sees the gap in the stream, asks for the
//   picture, and converges (red window_gap_want_off: the want is not sent, FAIL at the client at once; red window_join_hold_off is the
//   join arm's).
//   join -- the host draws three splotches one tick apart from the moment the client is world-ready, while the client's picture is still
//   on its way: the client parks them until it lands and draws the later ones, and ends equal (red window_join_hold_off: the draws are
//   not held and the older picture overwrites them, FAIL).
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
