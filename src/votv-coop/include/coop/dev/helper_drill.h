// coop/dev/helper_drill.h -- [dev] WHAT A HELPER OF THE HOST MAY DO TO ANOTHER (helper_drill=run; a no-op unless set).
//
// Three games: the host, the first client (the helper who tries) and the second (the one tried on, who only stands and
// is restarted once, at the host's line `helper-drill: REJOIN G2`). The host conducts and alone says
// `rig: VERDICT helper-drill PASS|FAIL|INVALID`; the first client judges the answers its own commands get and says
// them in chat. Red: helper_guard_off=1, the host treats nobody as a helper, and the run FAILs at the kick.
// A run cut before its verdict leaves guest 2's mute and the `rights run` entries in the host's files; step 0 of the
// next run removes them.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::helper_drill {

// Once per pump tick in a session; a latched read when the row is off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the script starts over.
void OnDisconnect();

}  // namespace coop::dev::helper_drill
