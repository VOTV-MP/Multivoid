// coop/dev/presented_frame.h -- [dev] the one present listener that tells the frame instruments of each present:
// perf_probe (fps), frame_gaps (the drills' cost arms), input_focus_probe, worldless_frames (which feeds
// cover_watch) and tick_probe (frames beside world ticks). It hangs on ue_wrap/engine/present_seam. The engine's present is hooked only when a reader asks for
// presented frames, so a game with no reader on has no present hook.

#pragma once

namespace coop::dev::presented_frame {

// A reader that is on this run asks for presented frames; `reader` is a literal that names it. The first ask hooks the
// present. At boot, on the harness's boot thread, before the thread that drives the pump and any session exist. At the
// first of the lines `rig: READY hosting`, `world-ready` and `solo-world` where the game's window could present, a game that
// has presented no frame to the hook says so in one [ERROR] line naming every reader that asked.
void Need(const char* reader);

// At least one of the three present functions is hooked. False with no reader, with no signature found, or under
// presented_frame_red. Any thread, after boot.
bool Hooked();

}  // namespace coop::dev::presented_frame
