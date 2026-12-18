// coop/dev/nameplate_probe.h -- WHAT WOULD A NATIVE NAMEPLATE DRAW, AND WHAT WOULD IT COST? (a measure, before a design)
//
// The player's nameplate is an ImGui projection today; it is to move to the game's own UMG. Two things are unmeasured
// and the design rests on both, so this probe, beside the ImGui plate and never touching it, measures them. Row
// `nameplate_probe`:
//
//   glyphs  solo, at the main menu. A panel with one row per script (Latin, Cyrillic, Greek, Arabic, Hebrew, Thai, CJK, Hangul,
//           Kana, Devanagari, an emoji), each sample nick in the game's font_ui and in Roboto. Each row's text, font and drawn
//           size are logged, a screenshot is taken (coop-screenshots/nameplate_probe_glyphs.png) and the panel is removed.
//   cost    a host in a world. With the frame clock uncapped, the frame time (mean and 95th percentile, over 600 presented
//           frames, after a 60-frame settle) with no plates, with 1, 4 and 8 screen-space UMG plates, with 1, 4 and 8 world-space
//           UWidgetComponent plates, and with no plates again (the drift control). world-1 first logs whether a plain
//           component drew its render target before the known workarounds, and after them.
//
// The frame clock is the present gap (coop/dev/frame_gaps), the instrument the ragdoll cost arm uses: the pump's tick is a
// timer's, not the frame's. The per-frame placement rides daynightCycle_C::ReceiveTick, once per frame.
//
// It ends on `rig: VERDICT nameplate-probe PASS|INVALID -- <what it read>`: PASS means it ran, never that anything is good.
// DEV-ONLY, default off, and it WRITES: it adds widgets and actors and changes t.MaxFPS and r.VSync, all given back.

#pragma once

namespace coop::dev::nameplate_probe {

// The frame tail's entry (harness::pump::TickFrameTail), at the menu and in a world: a latched enum read when the row is off.
// Game thread.
void Tick();

}  // namespace coop::dev::nameplate_probe
