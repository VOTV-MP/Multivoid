// coop/dev/nameplate_drill.h -- [dev] the proof that the native nameplate is on the viewport at the peer's head (ini
// nameplate_drill=green|red|bubble / env VOTVCOOP_NAMEPLATE_DRILL; the host and client 1, the client plays no part but in bubble).
//
// The host waits until client 1's plate is on its screen well inside the view (the projected head clear of every edge, so the
// plate's own clamp does not move it). On the first tick Slate has laid the widget out, it judges what the engine holds:
//   - the plate is in the viewport (IsInViewport), visible, and its nick text and bar read the peer's nickname and health;
//   - its rect (the cached geometry, taken to viewport pixels) has its centre within 40 px of the snapshot's head x and its
//     bottom no lower than 4 px under the head y: both are window pixels.
// The reading is logged and SHOT-READY said first (run it at 1280x720), so a FAIL too comes with its picture. The first
// failing check says FAIL and ends the drill; all holding says PASS; 120 ticks later the reading is logged again with a second
// picture, as evidence only. `rig: VERDICT nameplate PASS|FAIL|INVALID`. INVALID when the plate never comes on screen (180 s)
// or is never laid out (60 s): a time bound says INVALID only. Red: the plate is never placed, and the rect check FAILs.
// Bubble: after the PASS the host waits for the emoji table, arms ui/nameplate_bubble's probe and says the chat drill's cue;
// client 1 says the chat drill's line; the host shoots when the probe reads seen and says `rig: VERDICT nameplate-bubble
// PASS|FAIL|INVALID` (chat_bubble_rich_off FAILs it).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill {

// True when the run's arm is red: ui::nameplate_widget leaves the plate unplaced. Latched on first call; false in every
// other arm and with the row off.
bool RedSkipPlace();

// Once per session drill tick. A no-op with the row off, after the verdict, and on a client except in the bubble arm.
// Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill
