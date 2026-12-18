// coop/dev/nameplate_drill.h -- [dev] the proof that the native nameplate is on the viewport at the peer's head (ini
// nameplate_drill=green|red / env VOTVCOOP_NAMEPLATE_DRILL; the host and client 1, the client plays no part).
//
// The host waits until client 1 is in its world and its plate is on the host's screen well inside the view (snapshot
// onScreen, the projected head clear of every edge, so the plate's own clamp does not move it). Then, on the first tick the
// plate's widget has been laid out by Slate after its first placement, it judges what the engine holds, not what we wrote:
//   - the plate is in the viewport (UUserWidget::IsInViewport) and its visibility is a visible one;
//   - its nick text block reads the peer's nickname, and its bar reads the snapshot's health;
//   - its cached geometry's centre is within 40 px of the projected head's x, and above the head.
// The head is converted into the same absolute space as the geometry (a windowed game's client origin is not the desktop's).
// The first check that fails says FAIL and ends the drill: no later check is read. Every check holding says PASS, after one
// SHOT-READY line with the plate on screen (run it with VOTVCOOP_RIG_RES=1280x720 for a picture to look at).
// `rig: VERDICT nameplate PASS|FAIL|INVALID -- <what it read>`. INVALID when the client's plate never comes on screen inside
// the view (180 s from both peers ready), or the plate was shown and never laid out (60 s): a time bound says INVALID only.
// Red: the plate is added to the viewport and never placed, so it stays at the top-left corner, and the geometry check says FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill {

// True when the run's arm is red: ui::nameplate_widget leaves the plate unplaced. Latched on first call; false in every
// other arm and with the row off.
bool RedSkipPlace();

// Once per session drill tick. A no-op unless the arm is green or red, off the host, and once the verdict is said.
// Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill
