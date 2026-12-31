// coop/dev/two_hands_drill.h -- [dev] what a door two players pull shows on a peer that drives it from both hands.
//   ini two_hands_drill=off|run / env VOTVCOOP_TWO_HANDS_DRILL; two_hands_red=off|put_back is its red.
// A host and two clients. Two players hold one door only when both take it at nearly the same moment: the drive of one
// parks the other's copy, and the game's grab refuses a body that does not simulate. So the run needs net.fakelag_ms,
// 150 on every peer. Slot 2 (the still hand) aims at a steady door its NavMesh reaches, slot 1 (the moving hand) at the
// same lid, and both take it on the host's "go". Slot 2 holds it without dragging; slot 1 drags it until it has turned
// (swinger_feed.h). Slot 2 is the higher slot, so its drive is the last to run on the host each tick.
// The host judges: once the drag has turned the door and 30 more poses of slot 1 are in, it samples its copy up to 60
// times, each sample counted while both slots drive the copy and their poses are 15 degrees or more apart. FAIL at the
// first sample not nearer the moving hand; PASS when all 60 are. After a PASS slot 1 lets go, then slot 2, and the host
// logs where the copy stands and whether it simulates. A FAIL ends the run at once, both hands letting go.
// The hands talk in the lobby chat (drill_chat.h). Lines are tagged [TWO-HANDS].

#pragma once

namespace coop::net { class Session; struct PropPoseSnapshot; }

namespace coop::dev::two_hands_drill {

// Game thread, once per pump tick; a single check when the row is `off`.
void Tick(coop::net::Session* session);

// From net_pump, right after remote_prop's Tick: the host's sample. A sample taken at the drill's own Tick runs before
// this tick's drive writes and reads what the frame steps between ticks left, where a drive of the moving hand still in
// flight has the last word: the still hand putting the copy back would go unseen.
void AfterDrives();

// The session ended: the lid, the walk and the counters belong to one world. A run still judged says INVALID.
void OnDisconnect();

// From remote_prop, the receiver of the held-prop stream: a PropPose from `slot` drove `actor`. The host keeps the two
// hands' newest poses of the held lid. A predicate test and a return when the drill is off. Game thread.
void NotePropPose(int slot, const coop::net::PropPoseSnapshot& pose, void* actor);

}  // namespace coop::dev::two_hands_drill
