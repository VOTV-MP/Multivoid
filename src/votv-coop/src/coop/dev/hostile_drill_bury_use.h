// coop/dev/hostile_drill_bury_use.h -- the bury_use drill arm, proving the host's judge of a client's use of a hole and of a fill refuses
// what it may not run, each for its own reason. Defensive testing of OUR OWN mod, per coop/dev/hostile_drill.h; nothing here ships enabled.
// The verdict is the family's marker line: PASS at INFO, FAIL and INCONCLUSIVE at WARN with a colon after the verdict (hostile_drill.cpp, Fail).

#pragma once

namespace coop::net { class Session; }

// The client's director first walks it up to a mound of the host's (a mound stands only on ground the dig takes) and it leaves a mark of where it
// stands (coop/dev/bury_drill_use). The HOST then digs two holes with the game's own spawn (and loads the erie plush's class, which a fresh world
// does not hold): one beside that mound, within the client's reach, and one beside another mound at least 18 m away. The client takes a brick
// into its hand, captures the brick's record and sends six forged asks through the lane's own send, one after the last one's answer, and
// the CLIENT judges at each answer (the sender decides: the host's word is the evidence):
//   a use of the far hole with the brick's record (refused: far; the first leg, since a judge that is off runs the verb for it),
//   a use of a hole id the host never gave (dead),
//   a use of the near hole with a record of the shovel's class while the hand holds the brick (hand),
//   a use of the near hole with a record of the erie plush's class (erie),
//   a use of the near hole with a record named for a list_farmPlants row (plant),
//   a fill of the near hole by a prop eid the host never gave (dead).
// A Consumed answer to any is the arm's FAIL: the host ran the hole's verb for an ask that must be refused. The red is the host's
// bury_judge_off, which runs the verb for every use that names a living hole, and so answers the first leg Consumed.
namespace coop::dev::hostile_drill::bury_use {

// Client (sender and judge), game thread, every pump tick.
void TickClient(coop::net::Session* s);

// Host, game thread, every pump tick: the two holes, once, staged once the erie class is loaded, the farm table reads and the client has left its
// mark, one try a second.
void TickHost(coop::net::Session& s);

// Back to the un-armed state (disconnect / re-arm).
void OnDisconnect();

}  // namespace coop::dev::hostile_drill::bury_use
