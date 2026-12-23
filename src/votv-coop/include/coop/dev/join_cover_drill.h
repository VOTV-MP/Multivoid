// coop/dev/join_cover_drill.h -- [dev] a client's join is one black cover from the press of Join to the finished world.
//
// Set on the peer that joins, started at the main menu with no net role: once the server browser is open the drill
// dials net.peer:net.port and closes the browser, as a press on Join does, then counts every presented frame
// (coop/dev/cover_watch) until `rig: READY joined`, and says `rig: VERDICT join-cover ...`:
//   FAIL     a frame was presented with no cover standing, or a tick found the cover standing by our flag and not on
//            the viewport (said at the first one); the cover's first line went back a step, or said the player is being
//            taken out; or the cover is down and the input is not the game's alone, the cursor shows or a dialog is held
//            that was not before the join.
//   PASS     none of that, then `join-cover: DONE on client`. The reason names how long after `joined` the cover went
//            down, the steps seen and any the join skipped.
//   INVALID  the dial was refused, the join ended before it completed, no frame was presented, no new world came up, the
//            cover was still up 10 s after `joined`, or the game's input mode or cursor cannot be read.
// join_cover_drill=red is the same drill with the cover not rebuilt in a new world (SkipsRebuild): it must say FAIL at
// the first frame presented without it. Off unless the row is set; a host never has the browser open.

#pragma once

namespace coop::dev::join_cover_drill {

// From the harness's boot: with the drill on, asks for presented frames (coop/dev/presented_frame).
void OnBoot();

// From harness::pump::TickFrameTail, after the cover's own tick. Game thread.
void OnFrameTail();

// Every readiness milestone the rig is told (coop/session/rig_ready.h); `joined` ends the count. Any thread.
void OnMilestone(const char* milestone);

// The red arm: ui/join_cover builds no tree in a new world.
bool SkipsRebuild();

}  // namespace coop::dev::join_cover_drill
