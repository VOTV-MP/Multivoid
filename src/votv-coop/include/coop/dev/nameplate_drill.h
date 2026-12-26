// coop/dev/nameplate_drill.h -- [dev] the proof that the native nameplate is on the viewport at the peer's head (ini
// nameplate_drill=green|red|bubble|styles|styles_off_ignored|hold / env VOTVCOOP_NAMEPLATE_DRILL; the host and client 1; the
// client plays no part but in bubble, styles and hold).
//
// The host first puts itself beside client 1 by the director's stand (no stand, a refused or unlanded teleport is INVALID), then waits until
// client 1's plate is on its screen well inside the view (the projected head clear of every edge). A plate is read only once Slate
// has laid the widget out and the projected head has stood within a pixel for three ticks running. It then judges what the engine
// holds: the plate is in the viewport and visible, its nick text reads the peer's nickname, its health element holds what the
// viewer's style names (nameplate_drill_style.h), and its rect has its centre within 40 px of the head's x and its bottom no lower
// than 4 px under the head y (window pixels). SHOT-READY is said first (run it at 1280x720), so a FAIL has its picture; 120 ticks
// after the PASS a second reading is evidence only. `rig: VERDICT nameplate PASS|FAIL|INVALID`; a time bound says INVALID only.
// Red: the plate is never placed (the rect FAILs); `styles_off_ignored` FAILs at the Off step. Bubble: after the PASS the emoji
// table, ui/nameplate_bubble's probe and the chat drill's cue and line, `rig: VERDICT nameplate-bubble` (chat_bubble_rich_off
// FAILs it). Styles (nameplate_drill_style.h) and hold (nameplate_drill_hold.h) take the same stage and say `rig: VERDICT
// nameplate-styles` and `nameplate-hold`. The health bar's tint is not judged (no reader).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill {

// True when the run's arm is red: ui::nameplate_widget leaves the plate unplaced. Latched on first call; false in every
// other arm and with the row off.
bool RedSkipPlace();

// True when the run's arm is styles_off_ignored: ui::nameplate_widget draws its plates on under the style Off. Latched.
bool RedIgnoresOff();

// True in the hold arm with nameplate_hold_red=fraction: ui::nameplate_widget places a plate at the fraction of a pixel it is
// asked at. Latched.
bool RedPlaceFraction();

// True in the hold arm with nameplate_hold_red=bubble: ui::nameplate_widget holds a plate on the screen by its root, bubble
// included. Latched.
bool RedHoldRoot();

// True in the hold arm with nameplate_hold_red=lift: coop::plate_lift stands every plate 33 cm over the head. Latched.
bool RedLiftConstant();

// Once per session drill tick. A no-op with the row off and after the verdict, and on a client except in the bubble, styles and
// hold arms.
// Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill
