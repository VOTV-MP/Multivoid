// coop/dev/tick_probe.h -- [dev] tick_probe: where the mod's work falls against the world's tick (UWorld::Tick),
// counted at the probe's slots of its detour, before and after each tick of the game's world (ue_wrap/core/world_tick).
// Once a second one `tick-probe:` line: ticks by menu, gameplay or other world, frames presented, the mod's frames that
// ran inside a tick and between two, session ticks, the class tests answered before their class was listed
// (ue_wrap/core/late_class), and how the first other player's body, one moving creature copy and the prop in another
// player's hand moved from tick to tick. It changes nothing of the mod; its rows tick_probe_fps, tick_probe_minimize,
// tick_probe_turn and tick_probe_held change the run it measures. With tick_probe_turn the name plates are set beside
// their heads too (coop/dev/tick_probe_plate). Above sixty frames a second the verdict judges what the frames between
// two ticks show (coop/session/frame_step).

#pragma once

namespace coop::dev::tick_probe {

// From the harness's boot. With tick_probe=1: asks for presented frames (coop/dev/presented_frame), takes the world
// tick's probe slots and listens for the world being ready and for a session's end. With the row off it does nothing.
void OnBoot();

// Counts one presented frame. Called by coop/dev/presented_frame, on the thread that presents.
void NoteFrame();

// The totals of each world kind as `tick-probe: SUMMARY` lines, when ticks were counted since they were last said.
// Called at a session's end (coop/session_ended), and by the probe at a menu world that follows gameplay. Game thread.
void SayTotals();

}  // namespace coop::dev::tick_probe
