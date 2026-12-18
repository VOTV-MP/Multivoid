// coop/dev/nameplate_probe.h -- WHAT WOULD A NATIVE NAMEPLATE DRAW, AND WHAT WOULD IT COST? (a measure, before a design)
// The nameplate is an ImGui projection today and is to move to the game's own UMG. This probe, beside the ImGui plate and
// never touching it, measures what the design rests on. Row `nameplate_probe`:
//   glyphs  solo, at the main menu: a panel with a row per script (Latin to Devanagari, an emoji), each nick in font_ui and
//           in Roboto; each row's text, font and drawn size logged, a screenshot, the panel removed.
//   cost    a host in a world, the frame clock uncapped: the frame time (mean, p95; 600 presented frames after a 60-frame
//           settle) with no plates, 1, 4 and 8 screen-space UMG plates, 1, 4 and 8 world-space UWidgetComponent plates, and
//           no plates again. Each world plate is logged with its render target, blend mode and draw size.
//   fallback  solo, at the main menu: the glyph rows with a column in a UFont built at run time from font_ui's faces and
//           Windows font files (ue_wrap/engine/font_fallback; nameplate_probe_fallback.cpp), and a row of Latin, Hebrew,
//           Latin whose drawn order the shot shows (the text block's shaping options are logged).
// The frame clock is the present gap (coop/dev/frame_gaps, as the ragdoll cost arm), the pump's tick being a timer's. The
// screen plates are placed once per frame from daynightCycle_C::ReceiveTick.
// It ends on `rig: VERDICT nameplate-probe PASS|INVALID -- <what it read>`: PASS means it ran; INVALID when the frame stays at
// 60 fps with the cap lifted or a world plate does not draw. DEV-ONLY, default off, and it WRITES: widgets, actors, and the
// frame limit, vsync, smoothing and fixed frame rate (given back).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::nameplate_probe {

// The frame tail's entry (harness::pump::TickFrameTail), at the menu and in a world: the glyphs and fallback arms; a latched
// enum read when the row is off. Game thread.
void Tick();

// The cost arm, ticked with the session (dev_lanes), since it starts when the host has seen its client's join finish.
void TickSession(coop::net::Session& session);

}  // namespace coop::dev::nameplate_probe
