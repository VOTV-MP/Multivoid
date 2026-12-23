// coop/dev/births_drill.h -- [dev] the creature births' drill (the births_drill row, VOTVCOOP_BIRTHS_DRILL, BOTH peers,
// VOTVCOOP_CAN_DIR on both): who bears a creature in a two-player game. The host drives, the guest runs the host's
// commands, and the host alone says `rig: VERDICT births PASS|FAIL|INVALID`. After a step's body the host counts what
// his game bore of the step's classes, drains his enrolment and sends a drill marker with class and count; the guest
// judges on the marker's receipt. MUTATES the world: the clock, the moon, creatures and props stood, the spawn menu's
// right granted and taken back.
// Steps, in this order: kept (before the guest joins the host stands a kerfur and a follower: the guest's adoption binds
// both), loading (a deer born while the guest loads), krampus, slithers, follower, egg, treehouse, hound, toolgun, thief,
// rejoin. `on` is all of them; a list names the ones wanted; `alone` is the host with no guest, whose tree must bear.
// The rig's marks: `births: the kept creatures stand` (--client-after, for kept) and `births: the guest is ready to
// rejoin` (--rejoin-marker, for rejoin). Reds: the births_red row (coop/dev/births_red.h).

#pragma once

#include <windows.h>

namespace coop::net { class Session; }

namespace coop::dev::births_drill {

// Opens the marker's door when the row is set. Safe every tick. Game thread.
void Install(coop::net::Session* session);

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::births_drill
