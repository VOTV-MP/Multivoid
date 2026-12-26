// coop/dev/gameover_drill.h -- [dev] the revive after a Bad Sun's death leaves no game-over sequence, nor its screen.
//   guest -- the client in slot 1 is judged; the host brings the sun when the guest says it stands.
//   alone -- the host itself is judged, with no peer connected.
// The judged player: once the revive can answer a death, is put at the KPP gate (open sky), gets the Bad Sun at 08:00,
// has its health written to 10 once the sun lives, and is judged after the death, at the end of the revive's cleanup and a
// second of the world's time later: one sequence stood and none does, neither its screen nor a black screen is on the
// viewport, the view is on the player and the game is not paused. While the knob is on, every peer cancels the sun's
// `badsun_0` achievement.
// Lines: "[GAMEOVER-DRILL] ..." and "rig: VERDICT gameover PASS|FAIL|INVALID", said by the judged peer; the guest
// arm's host says only INVALID, when it cannot bring the sun.
// Run: --config gameover_drill=guest (or alone). Red, a FAIL in both arms: death_gameover_off=1 leaves the sequence
// standing.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::gameover_drill {

// Once per session (the pump's install).
void Install(coop::net::Session* session);

// Game thread, once per pump tick; a single latched read when off.
void Tick();

// Back to the start. A session that ends between the death and its judgment is a FAIL: a failed revive flees. A
// rejoin's peers run the drill again.
void OnDisconnect();

}  // namespace coop::dev::gameover_drill
