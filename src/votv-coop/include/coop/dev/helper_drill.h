// coop/dev/helper_drill.h -- [dev] WHAT A HELPER OF THE HOST MAY DO TO ANOTHER (helper_drill=run|bringfloor; a no-op
// unless set).
//
// Three games: the host, the first client (the helper who tries) and the second (the one tried on). The host conducts
// and alone says `rig: VERDICT helper-drill PASS|FAIL|INVALID`; the first client says in chat what its own commands
// were answered. A run cut before its verdict leaves guest 2's mute and the `rights run` entries in the host's files;
// step 0 of the next run removes them.
//
// run: the second only stands and is restarted once, at the host's line `helper-drill: REJOIN G2`. Red:
// helper_guard_off=1, the host treats nobody as a helper, and the run FAILs at the kick.
// bringfloor: the host's test of the place a guest claims (coop/player/firm_ground). The host asks it about six places,
// then the first client brings the second from the base to the KPP gate. With helper_pose_forge=under|air the first
// client first claims a false place (coop/dev/pose_forge). Red: bring_floor_off=1, the claim is taken as it stands and
// the run FAILs at the forged bring.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::helper_drill {

// Once per pump tick in a session; a latched read when the row is off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the script starts over.
void OnDisconnect();

}  // namespace coop::dev::helper_drill
