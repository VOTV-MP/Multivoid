// coop/dev/tick_probe.h -- [dev] tick_probe: where the mod's work falls against the world's tick (UWorld::Tick),
// counted at a detour of it (ue_wrap/core/world_tick). Once a second one `tick-probe:` line: world ticks by the kind of
// world, frames presented, the drains of the posted-task queue inside a tick and between two, session ticks, ticks at
// which the world refuses spawns, the class tests answered before their class was listed (ue_wrap/core/late_class), and
// how the first other player's body moved from tick to tick. It changes nothing of the mod; its rows tick_probe_fps,
// tick_probe_minimize and tick_probe_turn change the run it measures. With tick_probe_turn the name plates are set
// beside their heads too (coop/dev/tick_probe_plate).

#pragma once

namespace coop::dev::tick_probe {

// From the harness's boot. With tick_probe=1: asks for presented frames (coop/dev/presented_frame), detours the world's
// tick and listens for the world being ready and for a session's end. With the row off it does nothing.
void OnBoot();

// Counts one presented frame. Called by coop/dev/presented_frame, on the thread that presents.
void NoteFrame();

// The totals of each world kind as `tick-probe: SUMMARY` lines, when ticks were counted since they were last said.
// Called at a session's end (coop/session_ended), and by the probe at a menu world that follows gameplay. Game thread.
void SayTotals();

}  // namespace coop::dev::tick_probe
