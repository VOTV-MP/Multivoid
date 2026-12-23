// coop/dev/presented_frame.h -- [dev] the one present listener that tells the frame instruments of each present:
// perf_probe (fps), frame_gaps (the drills' cost arms), input_focus_probe, and worldless_frames (which feeds
// cover_watch). It hangs on ue_wrap/engine/present_seam, not on the overlay, so what the overlay does with a present
// changes none of their counts.

#pragma once

namespace coop::dev::presented_frame {

// Adds the listener. At boot, before the overlay's Init hooks the present and adds its own listener.
void Install();

}  // namespace coop::dev::presented_frame
