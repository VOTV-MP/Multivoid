// coop/dev/worldless_frames.h -- how many frames does the game PRESENT while no
// world exists?
//
// The frame half of the native browser's pre-build measurement, split into its own
// TU because it shares nothing with the UMG census next door: a different thread
// (render, not game), a different call site (the engine's present, not the ui_menu
// Tick observer), and no state in common but the arming flag.
//
// WHY THE NUMBER MATTERS. A UMG surface needs a world to draw into, so whether the game
// ever presents a frame with no world says whether anything of ours could be shown in
// such a window.
//
// Armed by the SAME row as the census: `[dev] native_ui_probe=1`.

#pragma once

namespace coop::dev::worldless_frames {

// From the harness's boot: with the row on, asks for presented frames (coop/dev/presented_frame).
void OnBoot();

// Call once per PRESENTED frame, from coop/dev/presented_frame, on the thread that presents. Also
// feeds coop/dev/cover_watch. Costs two relaxed bool loads when both are off.
void NoteFrame();

}  // namespace coop::dev::worldless_frames
