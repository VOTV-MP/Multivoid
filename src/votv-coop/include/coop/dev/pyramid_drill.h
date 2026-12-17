// coop/dev/pyramid_drill.h -- drill: the walking pyramid's brain is the host's and its gather reaches the client (ini
// pyramid_drill=off|gather / env VOTVCOOP_PYRAMID_DRILL; BOTH peers; reds: pyramid_brain_gate_off (client),
// pyramid_gather_relay_off (host)).
//
// One arm, `gather`, ending on `rig: VERDICT pyrdrill-host PASS|FAIL|INVALID` and `rig: VERDICT pyrdrill-client ...`
// (coop/session/rig_verdict.h). The peers pace each other with drill_chat words (coop/dev/drill_chat.h): the client says its
// watches stand, the host forces the night and the pyramid event, rings every live killerwisp around the pyramid when its
// seeWisps picks none, and says the gather when the wisp's gather ran; the client judges first and the host prints after.
//   client   PASS when the mirror's gathering was latched by the replay of the host's gather (the lane's replay success), the
//            lane refused some brain body, and no body of the four ran on the client but the replay's own checkIfReached.
//            FAIL at the first brain body that runs ("the mirror's brain ran <fn>"), at the host's word with no PyramidGather
//            received, or at a replay dropped at its deadline.
//   host     PASS on the client's pass when its own gather watch relayed; FAIL on the client's FAIL, or when the watch sent nothing.
//   INVALID  no pyramid is born, no gather runs within the bound after the wisps were ringed, or a peer's word never comes. A peer's
//            INVALID is told to the other as a chat word, which ends its run; the bounds nest (pyramid_drill_detail.h).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::pyramid_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
//
// With pyramid_gather_entry on, the client's PASS also needs the entry route's four facts (piramid_sync.h, EntryReads):
// gathering right after the graph call and on the next tick, isWalking down, the wisp mirror's gathered up, and the montage's
// begin notify seen. A wrong one is the FAIL, as is a montage that ended with no begin notify.
void Tick(coop::net::Session* session);

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::pyramid_drill
