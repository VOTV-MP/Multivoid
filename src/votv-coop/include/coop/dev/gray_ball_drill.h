// coop/dev/gray_ball_drill.h -- [dev] a Gray and a scout ball look and sound on a client as on the host (their rows in
// npc_mirror_families). gray_ball_drill=1 on the host and one client. The host bears a grayTest_C and a tentacleBall_C beside
// slot 1. Slot 1 says whether each copy's mesh hangs on its spring arm and how often each creature's sound event ran,
// as soon as that decides: at once for a mesh off its arm or a sound in the copies' first 3 s (the game arms a timer,
// it does not sound at birth), else once it has heard two hums and a chatter, or once the host has heard four hums and
// two chatters of its own. PASS needs both meshes on the arm, no sound at birth, two hums and a chatter. The host says
// `rig: VERDICT gray-ball PASS|FAIL|INVALID`; a bound, or a creature gone early, says INVALID only. Red:
// creature_present_off, on the client. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::gray_ball_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::gray_ball_drill
