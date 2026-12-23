// coop/dev/nameplate_probe.h -- WHAT WOULD A NATIVE NAMEPLATE DRAW, AND WHAT WOULD IT COST? (a measure, before a design)
// The nameplate is the game's own UMG (ui/nameplate_widget). This probe, beside the plate and never touching it, measures
// what that design rests on. DEV-ONLY, default off, and it WRITES: widgets, actors, and the frame limit, vsync, smoothing
// and fixed frame rate (given back). The arms of its row `nameplate_probe`:
//   glyphs  solo, at the main menu: a panel with a row per script (Latin to Devanagari, an emoji), each nick in font_ui and
//           in Roboto; each row's text, font and drawn size logged, a screenshot, the panel removed.
//   cost    a host in a world, the frame clock uncapped: the frame time (mean, p95; 600 presented frames after a 60-frame
//           settle) with no plates, 1, 4 and 8 screen-space UMG plates, 1, 4 and 8 world-space UWidgetComponent plates, and
//           no plates again. Each world plate is logged with its render target, blend mode and draw size.
//   letters  solo, at the main menu: the glyph rows, a mixed-direction row and a line per language in the game's own
//           font_ui, font_terminal and Roboto; judged as Tick says.
// The frame clock is the present gap (coop/dev/frame_gaps); screen plates are placed from daynightCycle_C::ReceiveTick.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::nameplate_probe {

// From the harness's boot: the 'cost' arm asks for presented frames (coop/dev/presented_frame).
void OnBoot();

// The frame tail's entry (harness::pump::TickFrameTail), at the menu and in a world: the glyphs and letters arms; a latched
// enum read when the row is off. Game thread.
//
// Each arm ends on `rig: VERDICT nameplate-probe PASS|FAIL|INVALID -- <what it read>`. glyphs and cost: PASS means it ran,
// INVALID that the frame stayed at 60 fps with the cap lifted, a world plate did not draw, or the frame settings were not
// given back. letters: FAIL when a judged line draws as wide as its twin, the same line with boxes for the letters neither
// its font nor the engine's fallback face has. A line that lost only some of them passes: the shot is for that. INVALID: a
// font that was not written (unless font_letters_off), or a size unread.
void Tick();

// The cost arm, ticked with the session (dev_lanes), since it starts when the host has seen its client's join finish.
void TickSession(coop::net::Session& session);

}  // namespace coop::dev::nameplate_probe
