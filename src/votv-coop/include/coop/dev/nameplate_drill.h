// coop/dev/nameplate_drill.h -- [dev] the proof that the native nameplate is on the viewport at the peer's head (ini
// nameplate_drill=green|red / env VOTVCOOP_NAMEPLATE_DRILL; the host and client 1, the client plays no part).
//
// The host waits until client 1's plate is on its screen well inside the view (the projected head clear of every edge, so the
// plate's own clamp does not move it). On the first tick Slate has laid the widget out, it judges what the engine holds:
//   - the plate is in the viewport (IsInViewport), visible, and its nick text and bar read the peer's nickname and health;
//   - its rect (the cached geometry, taken to viewport pixels) has its centre within 40 px of the snapshot's head x and its
//     bottom no lower than 4 px under the head y: both are window pixels.
// The reading is logged and SHOT-READY said first (run it at 1280x720 for a readable picture), so a FAIL too comes with its
// picture. The first failing check says FAIL and ends the drill; all holding says PASS. The log line carries the viewport, the DPI
// scale, both rects, the head and the distance; 120 ticks after a PASS it is logged again with a second picture, as evidence only.
// `rig: VERDICT nameplate PASS|FAIL|INVALID`. INVALID when the plate never comes on screen (180 s) or is never laid out (60 s):
// a time bound says INVALID only. Red: the plate is never placed, stays at the top-left corner, and the rect check FAILs.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill {

// True when the run's arm is red: ui::nameplate_widget leaves the plate unplaced. Latched on first call; false in every
// other arm and with the row off.
bool RedSkipPlace();

// Once per session drill tick. A no-op unless the arm is green or red, off the host, and after the verdict and its later reading.
// Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill
