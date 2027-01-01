// coop/dev/births_drill.h -- [dev] the creature births' drill (the births_drill row, VOTVCOOP_BIRTHS_DRILL, BOTH
// peers, VOTVCOOP_CAN_DIR on both): who bears a creature or a listed world actor in a two-player game. The host
// drives, the guest runs the host's commands, and the host alone says `rig: VERDICT births PASS|FAIL|INVALID`. After
// a step's body the host counts what his game bore of the step's classes, drains his enrolment and sends a drill
// marker with class and count; the guest judges on the marker's receipt. MUTATES the world: the clock, the moon,
// creatures and props stood, the spawn menu's right granted and taken back.
// Steps, in this order: kept (before the guest joins the host stands a kerfur and a follower: the guest's adoption
// binds both), loading (a deer born while the guest loads), krampus, slithers, follower, egg, treehouse, hound,
// toolgun, fireball (a krampus throws one, and the guest's mirror is judged by its making), toolactor (one press of
// the guest's spawn tool for a world actor), ownfire (the guest's own bottle lights its own fires), tv (a TV spawner
// leaves the host's one TV), thief, rejoin.
// `on` is all of them; a list names the ones wanted; `alone` is the host with no guest, whose tree must bear. The
// rig's marks: `births: the kept creatures stand` (--client-after, for kept) and `births: the guest is ready to
// rejoin` (--rejoin-marker, for rejoin). Reds: the births_red row (coop/dev/births_red.h).

// thief: a slapper hunts the player whose deed brought it. The guest's theft: his pillow's start a 130 m route away, the
// host at its middle with a brick, whom the slapper passes on its way to slap the guest. The guest's use of the notepad
// and of the crate: each slapper hunts him. The host's own pillow: it hunts the host. With rejoin listed after it, a
// slapper of the guest's walks off the moment he leaves. Its reds: the slapper_red row (coop/dev/slapper_red.h).

#pragma once

#include <windows.h>

namespace coop::net { class Session; }

namespace coop::dev::births_drill {

// A world actor's mirror was made here: counted while the drill is on. Game thread.
void NoteMirror(const wchar_t* className);

// Opens the marker's door when the row is set. Safe every tick. Game thread.
void Install(coop::net::Session* session);

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::births_drill
