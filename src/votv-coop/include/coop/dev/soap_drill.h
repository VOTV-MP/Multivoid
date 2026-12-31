// coop/dev/soap_drill.h -- [dev] a soap bar's uses are the host's (`[dev] soap_drill` on both; VOTVCOOP_SOAP_DRILL; one
// client).
//
// The HOST stands a soap bar with 2 uses beside the client and names it by its element id. The CLIENT takes a dry sponge into its
// hand and uses the bar through the game's own playerUsedOn; once its ask is answered it says what its copy reads. The host's bar
// and the client's copy must read 1. The client dries the sponge and uses the bar again: it must be gone on both. The host says
// `rig: VERDICT soap PASS` then, FAIL at the first count that differs, INVALID when a step ended on no event. Red: soap_red=ask
// (client): its use runs on its copy unasked, and the host's bar still reads 2.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::soap_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::soap_drill
