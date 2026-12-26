// coop/dev/solo_trip_drill.h -- drill: a host alone takes the game's trips and keeps the game's rules
// (ini solo_trip_drill=off|caves|puddle|event|visit|guest|reload|reloadguest / env VOTVCOOP_SOLO_TRIP_DRILL; the host only).
//
// One arm a run, on a settled hosted world, `rig: VERDICT solo-trip PASS|FAIL|INVALID`:
//   caves   alone: the sl_caves door's own "Enter". The session stops while the main map still stands, sl_caves
//           stands with a player, the line about the closed server is said once there, the caves' own door leads
//           back, the slot is written by the game's saves alone and no line of ours is at ERROR.
//   puddle  alone: a puddle_C authors the travel to sl_goop. The puddle stands at the session's stop, sl_goop
//           stands.
//   event   alone, in an event: the pause menu's Main menu press asks the game and stays in the world.
//   visit   alone: a clip's trip to the backrooms arrives, and a death there brings the player back.
//   guest   a seated client: the travel to sl_caves is refused and the session runs; in an event Main menu leaves.
//   reload, reloadguest: the main map loaded again, below.
// Every wait ends on the drill's own reading of an event; its bound only says INVALID and names the step.

#pragma once

namespace coop::net { class Session; }

// The main map loaded again, by the Sandbox menu's own "Go to main map" (a world started in Sandbox):
//   reload  alone: the session stops in the world before, the main map stands anew with a player at its controls, the
//           line about the closed server is said once.
//   reloadguest  a seated client: the press is refused and told, the world and the session stand.
// The reds: solo_trip_red=refuse (coop/net/host_alone answers false): caves and event must FAIL. sub_level_refuse_off=1
// (no trip is judged): reload and reloadguest must FAIL at the world that changed under the running session.
namespace coop::dev::solo_trip_drill {

// One step. From the frame's tail, which runs with no session: the trips end it. A latched read when off. Game
// thread.
void Tick(coop::net::Session* session);

// A session teardown, run while the stopped session's world still stands or not: the drill reads which. Game
// thread.
void OnSessionStop();

}  // namespace coop::dev::solo_trip_drill
