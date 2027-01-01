// coop/dev/desk_dial_drill.h -- drill: the signal desk's polarity dial turned by the clients, judged by the host (ini
// desk_dial_drill=turn|same|left, env VOTVCOOP_DESK_DIAL_DRILL, on EVERY peer; three peers for `same` and `left`).
//   turn -- a client turns the dial by wheel notches (six up, a short hold, six back), three times, and says where its own
//           dial stopped; at that line the host's dial must be at rest at that offset. Red: dial_handoff_off (the stop
//           sends no offset).
//   same -- the first client turns up and holds, the second turns down against it: only the holder's turn may apply. Then
//           the first turns back, and the host and the second must read rest, the host at the offset the first stopped at.
//           Red: dial_holder_off (the host holds no dial for anyone).
//   left -- the first client leaves the dial turning; the second, a few seconds on, must be able to turn it, on every
//           desk; then the host leaves it turning and the second turns it back to rest. Red: dial_idle_off (a dial left
//           turning stays its last turner's).
// The host says `rig: VERDICT desk-dial-<arm> PASS|FAIL|INVALID` and `desk-dial: DONE on host`; the reds are set on every
// peer. Lines tagged [DESK-DIAL].
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::desk_dial_drill {

// Game thread, once per pump tick; a latched read when off.
void Tick(coop::net::Session* session);

// The session ended: the legs start over.
void OnDisconnect();

}  // namespace coop::dev::desk_dial_drill
