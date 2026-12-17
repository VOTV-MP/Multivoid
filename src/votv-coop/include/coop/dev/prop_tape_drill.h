// coop/dev/prop_tape_drill.h -- [dev] the office tape's repair is the host's (`[dev] prop_tape_drill=tape_fix|tape_fix_authored|
// tape_refuse_full|tape_last_use` on the host and the client; VOTVCOOP_PROP_TAPE_DRILL; one client, the host's row seeding the last arm). Each arm says
// `rig: VERDICT proptape-<fix|fixauth|refuse|last> PASS|FAIL|INVALID`, judged by the client at an event and with a red. The host spawns a
// beer bottle at the client's body (damaged by the host in two arms, by the client in one) and names it; the client takes an office tape into its hand and presses
// the tape's left click on it as the player does. The verdicts are decided by the answer's arrival, the host's word behind its own
// rows, and the host's hand lane; a bound only says INVALID.
//   tape_fix         -- the damaged bottle is repaired: every peer reads full health, the answer says repaired and 31 uses left, and
//                       the client's tape reads 31. Red tape_verb_off: the press is never asked (the copy ran it alone).
//   tape_fix_authored -- the client claims the bottle as its syncer and damages its own copy, the host takes that report, the tape
//                       repairs it, and the client's copy reads full health: the host's raise is told to the author too. Verdict
//                       proptape-fixauth. Red: prop_health_off on the host alone (its drain tells nobody).
//   tape_refuse_full -- a bottle at full health: the answer says the object is fine, the game's hint shows, nothing moves.
//   tape_last_use    -- the host's count for the hold is seeded at 1: the repair takes the last use, the client's tape is destroyed
//                       and the host's mirror of the client's hand is empty.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::prop_tape_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start over.
void OnDisconnect();

}  // namespace coop::dev::prop_tape_drill
