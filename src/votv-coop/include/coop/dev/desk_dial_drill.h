// coop/dev/desk_dial_drill.h -- drill: the signal desk's polarity dial turned by the clients, judged by the host (ini
// desk_dial_drill=turn|same, env VOTVCOOP_DESK_DIAL_DRILL, on EVERY peer; the rig's three-peer form for `same`).
//
//   turn -- a client turns the dial by wheel notches (six up, a short hold, six back to rest), three times. Each time it
//           says where its own dial stopped in the lobby chat, and at that line the host's dial must be at rest and read
//           that offset (the stop hands the offset over); the host answers `ok`, and the client's next turn waits for it.
//   same -- two clients turn the SAME dial at once: the first turns up and holds, the second turns down against it, and
//           only the holder's turn may apply (the host's dial still reads the first's speed, the second's own dial the
//           same); then the first turns back to rest, and the host and the second must both read the dial at rest,
//           the host at the offset the first stopped at.
//
// The host says `rig: VERDICT desk-dial-turn|desk-dial-same PASS|FAIL|INVALID` and `desk-dial: DONE on host`. Reds, set on
// every peer: dial_handoff_off (turn: the stop sends no offset, the host's own integration stops where it stops) and
// dial_holder_off (same: the host holds no dial for anyone, so the second client's turn applies). Lines tagged [DESK-DIAL].
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::desk_dial_drill {

// Game thread, once per pump tick; a latched read when off.
void Tick(coop::net::Session* session);

// The session ended: the legs start over.
void OnDisconnect();

}  // namespace coop::dev::desk_dial_drill
