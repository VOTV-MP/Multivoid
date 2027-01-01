// coop/dev/locker_contents_drill.h -- [dev] what hides in the lockers is one thing for both players (coop/world/locker_contents_sync),
// judged on the client of a pair (ini locker_drill=on|red / env VOTVCOOP_LOCKER_DRILL, with VOTVCOOP_CAN_DIR on both). Before the
// client joins, the host runs the game's own dice until a head and a corpse lie in lockers; the client must hold the same ones and no
// others, the corpse's loose remains and its stain counted. Then a second round while it plays; its own dice, run 300 times, must
// add nothing; and a head spent by an opening on either side must be gone on both. The host marks each round on the same
// ordered lane behind its cues (drill_marker), and the client judges once at the mark: PASS or FAIL there, INVALID when a
// mark does not come in 60 s. The red FAILs at the first mark. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::locker_contents_drill {

// Once per tick while a world is up (dev_lanes); one latched read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::locker_contents_drill
