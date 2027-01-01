// coop/dev/car_charger_drill.h -- [dev] a car battery charger's clips and charge are the host's, on both peers
// (`[dev] car_charger_drill` on both; VOTVCOOP_CAR_CHARGER_DRILL; one client).
//
// The HOST stands a charger and a car battery at half charge, puts the blue clip on by the game's own drag and release, and names the
// charger. The CLIENT waits to see that clip and that charge, then puts the red clip on the same way. The host sees it, powers its own
// copy alone with the battery a breath short of full, and the client waits to see it full. `rig: VERDICT car_charger PASS` when every
// step showed on the other peer, FAIL when one did not, INVALID when the scene could not be made. Red: car_charger_gate_off=1 (client).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::car_charger_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::car_charger_drill
