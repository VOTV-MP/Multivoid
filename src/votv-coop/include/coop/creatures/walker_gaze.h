// coop/creatures/walker_gaze.h -- a client's gaze on the walking mannequins it has copies of.
//
// A walker freezes on ANY living player's gaze (coop/creatures/walker_gaze_host answers the walker's own gaze reads with the
// levels this module sends). For every copy whose state is applied (coop/creatures/walker_state_client), whatever it hunts, this
// module judges the game's own test on the copy, `isBoxInFrustum(player controller 0, the mesh's bounds) &&
// mesh.WasRecentlyRendered(3)`, the same two natives the walker's tick calls on the host and with the arguments its bytecode
// gives them, and sends the LEVEL (WalkerSeen {key, seen}): a new copy's first judgement at once whatever it is, then a "seen"
// at once, and an "unseen" once it has held for kUnseenHoldMs, since at the edge of the view the frustum test flips with the
// head's bob and each flip would be a word. A copy's end takes back a "seen" the host holds.

// THE POLL. Rendering and the camera's frustum announce nothing: no engine signal says "this mesh is on screen now", so every
// copy here is judged each frame, at 2-3 UFunction calls each (five walkers at most). With no copy the tick returns on one
// compare. Coop layer; game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::walker_gaze {

// Subscribe to the copies, once, from a client's session start. Game thread.
void Install(coop::net::Session& session);

// Per gameplay tick on a client: judge each copy, at any distance (the Blueprint's test has no range term), and send a level
// that changed. Returns on one comparison while there is no copy. Game thread.
void Tick();

// [dev] The mannequin drill's no_level red holds back this client's taking back of a "seen" from this call on, so that only the
// drill's step 4 sight is kept (an earlier sight on the way in would freeze the walker before the step). Game thread.
void ArmNoLevelRed();

// The session ended: nothing is held and nothing is sent. Game thread.
void OnDisconnect();

}  // namespace coop::walker_gaze
