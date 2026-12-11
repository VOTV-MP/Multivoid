// coop/dev/f1_tour_drill.h -- [dev] the F1 tour: every pane the menu offers this peer, shown once, by readiness.
//
// For the rig's `f1tour` verb, which captures the window on each page. Armed by the row f1_tour_drill=on|red_skip, on
// either peer or on both at once (each tours its own set): the host starts at `rig: READY hosting`, the client at
// `rig: READY joined`, and then once its offered set has held still for 30 frames, so the role gates are settled.
// It opens the menu and, for each pane of ui::dev_menu::OfferedPanes, selects it,
// waits until the render thread drew it twice (the probe reads the layout from the second frame), and says
//   f1-probe <cat>|<sub> hscroll_px=<n> frame_px=<n>   the pane's horizontal overflow, its framed-control height
//   f1-tour: PAGE <cat>|<sub>                          the rig captures the window now
// then waits for the rig's trigger file, multivoid-f1tour.next beside the exe, and deletes it when it takes it.
// The end is `rig: VERDICT f1-tour PASS|FAIL|INVALID`: PASS when every offered pane was shot; FAIL naming one that was
// not (red_skip leaves one out on purpose); INVALID when no pane is offered, a pane never draws, the trigger does not
// come within a minute, or the offered set changed. The developer's own categories are not toured.

#pragma once

namespace coop::dev::f1_tour_drill {

// The row is on or red_skip. Latched on first call; a static bool load after that.
bool Armed();

// Every readiness milestone the rig is told (coop/session/rig_ready.h): the host's hosting and the client's
// joined start the tour and open the menu. Any thread.
void OnMilestone(const char* milestone);

// Called at the end of ui::dev_menu::Render. A no-op unarmed, before the milestone and after the verdict.
// Render thread.
void Tick();

// Called by ui::dev_menu::Render inside `##content`, after the selected pane drew, when Armed(): the child's
// horizontal overflow (GetScrollMaxX) and the framed-control height (GetFrameHeight), in pixels. Render thread.
void NotePaneDrawn(float hscrollPx, float framePx);

}  // namespace coop::dev::f1_tour_drill
