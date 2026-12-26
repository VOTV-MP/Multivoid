// coop/dev/nameplate_drill_hold.h -- [dev] the hold arm of the nameplate drill (ini nameplate_drill=hold): a plate held in
// motion, and under a chat bubble, read from the rects the engine holds.
//
// After the stage the host writes the HUD stats style, keeps the away mark shown (ui/nameplate_compose's seam) and hands client
// 1's plate a head of its own (ui/nameplate_widget, DevSetHead), so the nick, the away picture and the food number all stand.
// Lockstep: the head slides a fraction of a pixel a tick for 240 ticks, then holds while the distance scale slides from 1.0 to
// 0.6 over 240 more. Each tick the rounded left and top of the away picture and of the food number, taken from the nick's, must
// hold; they may move only where the plate's scale stepped or a number of it changed. Bubble: the head stands 40 px under the
// top edge, 40 px from the left edge, then small (scale 0.6) 12 px under the top edge, where the body's top must stand at the
// margin; at each the host says a cue, client 1 a long line, and the body's rect before, under and after the bubble is one and
// the same, the bubble inside the viewport (nameplate_hold_bubble.png, at the first). Then the skins leg
// (nameplate_drill_skins.h). The first failing check ends the run: `rig: VERDICT nameplate-hold FAIL`, INVALID when a read or a
// bound failed, PASS at the end. Reds, row nameplate_hold_red: `fraction` places the plate at the fraction of a pixel (FAILs
// lockstep), `bubble` holds it by its root, bubble included (FAILs the bubble leg), `lift` (the skins leg). Every outcome puts
// the style row and the seams back. Game thread.

#pragma once

#include "coop/dev/nameplate_drill_style.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill_hold {

// The host's cues to client 1, one a spot, and the line client 1 says on each.
inline constexpr std::string_view kTopCue = "[nameplate-drill] host hold top";
inline constexpr std::string_view kLeftCue = "[nameplate-drill] host hold left";
inline constexpr std::string_view kFarCue = "[nameplate-drill] host hold far";
inline constexpr std::string_view kLongLine =
    "a long line for the nameplate drill, with words enough to wrap the bubble into several rows, so that it stands wide and tall "
    "over the nick when the head is near an edge of the screen";

using Run = coop::dev::nameplate_drill_style::Run;

// Host, once per tick while the arm runs (the stage is over and the plate is on screen). Going until the verdict is known; then
// `why` holds its reason.
Run HoldTick(uint64_t nowMs, std::string& why);

// Host, on every outcome: the style row and the seams go back. A no-op when the arm never ran.
void HoldEnd();

// Client: says the long line once for each of the host's cues in its chat feed. Judges nothing.
void TickClient(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill_hold
