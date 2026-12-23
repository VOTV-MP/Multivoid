// coop/dev/join_minimized_drill.h -- [dev] a client whose game window never presents a frame completes its join.
//
// A window that never presented has no overlay, so a call into it made by the SnapshotComplete case on the game
// thread faults and skips the rest of the case: the reconcile window stays up. At boot the client minimizes its
// own window, so the join runs with no frame. The first tick after `rig: READY joined` judges:
//   FAIL     the reconcile window is still up. Said at once, no later leg.
// Lowered by the snapshot's own completion, it waits for the join's cover to lift, the window still minimized:
//   PASS     the cover went down, then the window is restored and `join-minimized: DONE on client`.
//   INVALID  the present is not hooked, a frame came before the join completed, another cause lowered the window,
//            no cover stood, or the cover stayed up past a tick bound.
// Off unless config join_minimized_drill is set; on a host it logs that and does nothing.

#pragma once

namespace coop::dev::join_minimized_drill {

// Ask the game window to minimize, seconds before its first frame: at the first tick the frame and the minimize race.
// From the harness's boot, once the window is found and before the thread that drives the pump exists.
void OnBoot();

// Hold the window minimized through the join, judge at the first tick after the join completed, then wait for the
// cover. From harness::pump::TickFrameTail, after the cover's own tick. Game thread.
void OnFrameTail();

// Every readiness milestone the rig is told (coop/session/rig_ready.h); `joined` marks the join complete.
// Any thread.
void OnMilestone(const char* milestone);

}  // namespace coop::dev::join_minimized_drill
