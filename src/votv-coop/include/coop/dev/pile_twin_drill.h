// coop/dev/pile_twin_drill.h -- [dev] the pile twin drill: two chip piles of one kind a few millimetres apart are bound
// by a joiner each to its own element, and cleaning them leaves none on either peer (ini pile_twin_drill=1 / env
// VOTVCOOP_PILE_TWIN_DRILL, BOTH peers, with VOTVCOOP_CAN_DIR set to one folder for both; a fresh host world, one
// client).
//
// The HOST lays the pair 0.3 cm apart before any client's world is cut and, at the cut, leaves each pile's element id
// and position for the joiner. The CLIENT, as its join sweep begins (the binds done), requires a native at each spot
// bound to that spot's element: `rig: VERDICT pile-twin FAIL` there when it is not. Then the client walks to the
// second and sends what its use press would send for it (GrabIntent with its copy's id); the host, seeing the second
// pile gone and the first lying, destroys the first; each counts the piles left on the spots: PASS when both count
// none. The red is pile_twin_red on the client (the nearest-within-a-millimetre rule off). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::pile_twin_drill {

// Once at harness boot; a latched bool read when off. Starts the peer signal's clock there and arms the red.
void Init();

// Once per pump tick.
void Tick(coop::net::Session* session);

// The session ended.
void OnDisconnect();

// HOST, save_transfer: the capture of slot `peerSlot`'s world has just been taken. Leaves the pair for the joiner.
void NoteCaptured(int peerSlot);

// CLIENT, join_membership_sweep: the sweep is about to adjudicate. Judges the two bindings.
void NoteSweepBegin();

// CLIENT, join_membership_sweep: the lost-bracket backstop declared quiescence and no sweep ran. Says INVALID.
void NoteNoSweep();

// CLIENT, join_membership_sweep: the sweep has run or was aborted; the cleaning may start.
void NoteSweepDone();

}  // namespace coop::dev::pile_twin_drill
