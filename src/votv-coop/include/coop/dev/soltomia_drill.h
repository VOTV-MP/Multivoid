// coop/dev/soltomia_drill.h -- drill: the garage Soltomia shows and throws on every machine, and a joiner is shown it too (ini
// soltomia_drill=off|show|join|end / env VOTVCOOP_SOLTOMIA_DRILL; BOTH peers, a fresh host; reds: soltomia_send_off,
// soltomia_join_off, soltomia_end_off on the host).
//
// Each arm ends on one `rig: VERDICT soltomia-drill PASS|FAIL|INVALID` line (coop/session/rig_verdict.h): the host says
// PASS or FAIL where it decides, a bound or an unreadable world says INVALID. The peers pace each other with drill_chat
// lines, which ride behind the cues on the one ordered channel. The host fires soltoClean by the event menu's seam and the
// director walks it into the Soltomia's box.
//   show  the client's copy stands at the host's place and yaw; the host walks out and back into the box (one copy, no
//         show ignored), types the garage keypad's own code and presses the garage door; at its Soltomia's end the copy is gone,
//         its throw's prop was ended and the client holds the host's one sponge. Red soltomia_send_off: no copy.
//   join  the client leaves (--rejoin, --rejoin-marker "soltomia-drill: CLIENT leaving"); once it is world-ready again
//         its copy must stand at the host's place and yaw, made by the host's row-2 answer. Red soltomia_join_off.
//   end   as show without the walk; the client's copy plays no montage, so only the host's end cue (131) can end it, and
//         the client reads its copy at the host's `ended` line. Red soltomia_end_off: the copy is still live.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::soltomia_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The session ended: back to the first step (the join arm remembers the first life).
void OnDisconnect();

}  // namespace coop::dev::soltomia_drill
