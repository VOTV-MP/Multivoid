// coop/dev/charger_drill.h -- [dev] a battery charger's slots are the host's, on both peers (`[dev] charger_drill` on both;
// VOTVCOOP_CHARGER_DRILL; one client).
//
// The HOST stands a charger, puts an accumulator into its fourth slot by the game's own verb and names it. The CLIENT waits to see
// that one, puts one of its own into the first slot and takes the host's out. The host then powers its own copy alone, the first
// slot a few percent short, and the client waits to see it full. `rig: VERDICT charger PASS` when every step showed on the other
// peer, FAIL when one did not, INVALID when the scene could not be made. Red: charger_gate_off=1 (client).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::charger_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::charger_drill
