// coop/dev/sat_print_drill.h -- [dev] what a SAT console prints for a line that only prints is read by everyone at it.
// The typist (slot 1, or the host) enters a console and types a command of its own, a line no command names, `debug help`
// and `time`. Slot 2's terminal shows the same console: once it shows the time, which the host runs with the change off
// too, it says which of the lines before it are there.
// Lines: "[SAT-PRINT] ..." and "rig: VERDICT sat_print PASS|FAIL|INVALID", said by the host.
// Run: --config sat_print_drill=client|host on all three. Red, a FAIL: sat_print_off=1.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::sat_print_drill {

// Game thread, once per pump tick; a string compare when off.
void Tick(coop::net::Session* session);

// A rejoin's peers run the drill again.
void OnDisconnect();

}  // namespace coop::dev::sat_print_drill
