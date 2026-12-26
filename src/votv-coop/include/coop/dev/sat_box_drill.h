// coop/dev/sat_box_drill.h -- [dev] another player at a SAT console leaves this machine's terminal alone.
// The host points its own terminal at ROOT under a name no console has and puts slot 1 before a console. Once slot 1's
// puppet stepped into that console's box here, the name must still stand; and slot 1, whose own player stepped in, must say
// its terminal shows that console.
// Lines: "[SAT-BOX] ..." and "rig: VERDICT sat_box PASS|FAIL|INVALID", said by the host.
// Run: --config sat_box_drill=1 on the host and slot 1. Red, a FAIL: sat_box_off=1.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::sat_box_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// A rejoin's peers run the drill again.
void OnDisconnect();

}  // namespace coop::dev::sat_box_drill
