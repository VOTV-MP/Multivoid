// coop/dev/sat_console_drill.h -- [dev] the SAT console's shared commands, typed on a client, run on the host.
//   HOST   -- once a client is in: lowers the first dish whose server works to 0.4242, a value no dish rests
//             at, the fixture the calibration lane carries to the client; counts where calibratteDish runs.
//             Its DONE line says it ran the client's lines on that client's terminal, one gift box more.
//   CLIENT -- in its world, its join over: points its terminal at the fixture dish, known by its value, as a
//             panel's init does, and types through enterCommand, where both of the terminal's inputs go:
//             "sd.cal", waiting for the host's echo then "Completed" and the dish at full precision here;
//             "sauce.get", one gift box more here; "sv.hash", the host's answer. calibratteDish running
//             here is the RED.
// sat_console_drill=rejoin: the host zeroes five dishes, the only client types "sd.calall" and its first life leaves
// once the run is busy and printing ("[SAT-DRILL] client: leaving mid-command", the --rejoin-marker); the host's run
// goes on alone, and the second life (--rejoin-env VOTVCOOP_SAT_CONSOLE_DRILL_LIFE=2) must be told "The terminal is
// busy" and get the run's lines. Red, sat_console_last_leave_off=1 on the host: its line starts a new run, FAIL.
// "[SAT-DRILL] FAIL" is a failed step (--fail-marker), "[SAT-DRILL] ABANDONED" a drill that could not do its part
// (--dead-marker). Run with sat_console_drill=run|rejoin|holds|conflict|conflict_red|solo.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::sat_console_drill {

// holds: two consoles held at once and one console held by one player (coop/dev/sat_console_drill_holds).
// conflict: the host zeroes five dishes, the client types "sd.calall" at the second console and the host types its own
// at the first once the client's run is live: the host must refuse it, naming the console that runs it, and run nothing
// ("[SAT-DRILL] host DONE" ends it). conflict_red: the client types "time" instead, which ends at once, so the host's line
// has nothing to clash with and runs: the drill must FAIL.
// solo: the host with no one joined enters a console and types "tw.check", which the lane must run and show on that
// console. Red: sat_console_solo_off=1, the lane never runs it and the drill must FAIL.
//
// Game thread, once per pump tick; two short string compares when off.
void Tick(coop::net::Session* session);

// The per-session half: a rejoin's peers run their legs again.
void OnDisconnect();

}  // namespace coop::dev::sat_console_drill
