// coop/dev/two_hands_drill.h -- [dev] what a door two players pull shows on a peer that drives it from both hands.
//   ini two_hands_drill=off|run / env VOTVCOOP_TWO_HANDS_DRILL; two_hands_red=off|put_back is its red.
// A host and two clients. Slot 2 (the still hand) takes a steady lid its NavMesh reaches, as a player does, and holds it
// without dragging. Slot 1 (the moving hand) takes the same lid and drags it until it has turned (swinger_feed.h). Slot 2
// is the higher slot, so its drive is the last to run on the host each tick.
// The host judges: once the drag has turned the door and 30 more poses of slot 1 are in, it samples its copy 60 times,
// each sample counted while both slots drive the copy and their poses are 15 degrees or more apart. PASS when every
// sample is nearer the moving hand; FAIL at the fifth that is not (or at the sixtieth, with any). After the verdict
// slot 1 lets go, then slot 2, and the host logs where the copy stands and whether it simulates.
// The hands talk in the lobby chat (drill_chat.h). Lines are tagged [TWO-HANDS].

#pragma once

namespace coop::net { class Session; struct PropPoseSnapshot; }

namespace coop::dev::two_hands_drill {

// Game thread, once per pump tick; a single check when the row is `off`.
void Tick(coop::net::Session* session);

// The session ended: the lid, the walk and the counters belong to one world.
void OnDisconnect();

// From remote_prop, the receiver of the held-prop stream: a PropPose from `slot` drove `actor`. The host keeps the two
// hands' newest poses of the held lid. A predicate test and a return when the drill is off. Game thread.
void NotePropPose(int slot, const coop::net::PropPoseSnapshot& pose, void* actor);

}  // namespace coop::dev::two_hands_drill
