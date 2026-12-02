// coop/dev/soltomia_drill.h -- drill: the garage Soltomia shows and throws on every machine, and a joiner is shown it too (ini
// soltomia_drill=off|show|join|end / env VOTVCOOP_SOLTOMIA_DRILL; BOTH peers, a fresh host; reds: soltomia_send_off,
// soltomia_join_off, soltomia_end_off on the host).
//
// Each arm ends on one `rig: VERDICT soltomia-drill PASS|FAIL|INVALID` line (coop/session/rig_verdict.h): the host says
// PASS, a peer says FAIL where it decides, a bound or an unreadable world says INVALID. The peers pace each other with
// drill_chat lines, which ride behind the cues on the one ordered channel. The host fires soltoClean by the event menu's
// seam and is walked into the Soltomia's box by the director.
//   show  the client's copy stands at the host's place and yaw; the host walks out of the box and back in and waits until
//         its box has run twice (the once-per-Soltomia send must not repeat: one copy, no show ignored); the host presses the garage door, and at its
//         Soltomia's end the copy is gone, its throw's prop was ended, and the client holds the host's one sponge.
//         Red soltomia_send_off: the client holds no copy at its first answer.
//   join  the host shows the Soltomia and the client leaves (--rejoin, --rejoin-marker "soltomia-drill: CLIENT leaving");
//         once the rejoined client's world is ready the host asks for its copy: it must stand at the host's place and
//         yaw, which only the host's answer to a joiner can have made, and that answer must be the row-2 one (shown, no
//         montage playing). Red soltomia_join_off: the rejoined client has none.
//   end   as show up to the door's press, without the walk out of the box; the client's copy plays no montage, so at the
//         host's Soltomia's end only the host's end cue (131) can have ended it, and the client reads its copy at that line.
//         Red soltomia_end_off: the host sends no 131 and the copy is still live.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::soltomia_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The session ended: back to the first step (the join arm remembers the first life).
void OnDisconnect();

}  // namespace coop::dev::soltomia_drill
