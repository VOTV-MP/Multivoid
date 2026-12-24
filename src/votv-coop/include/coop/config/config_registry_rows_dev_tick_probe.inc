// coop/config/config_registry_rows_dev_tick_probe.inc -- the [dev] rows of the tick probe (coop/dev/tick_probe.h)
// and the red of the held prop it judges.
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(tick_probe, "tick_probe", "dev", false, "VOTVCOOP_TICK_PROBE",
    "Probe (any peer, changes nothing of the mod): reads before and after each tick of the game's world and logs one "
    "'tick-probe:' line a second: ticks by menu, gameplay or other world, frames presented, the mod's frames inside a "
    "tick and between two, session ticks, the longest gap between ticks, and how the first other player's body moved "
    "from tick to tick, how one moving creature copy did and how the prop in another player's hand did; the class tests "
    "answered before their class was listed; "
    "'tick-probe: SUMMARY' lines at a session's end and at the quit to the menu. Says 'rig: VERDICT tick-probe PASS' after "
    "60 seconds of gameplay lines (75 with tick_probe_minimize), FAIL when the detour is refused. With tick_probe_fps above "
    "60 the verdict is also FAIL when the body, or a creature copy or a held prop with 200 moving samples or more, stood "
    "still on over 5% of its moving frames, or the name plates were turned and 0.5 px or more off their heads in the mean; "
    "INVALID when none of these was there to judge. A frame without a move counts only when the copy moves again within "
    "100 ms, so a start, a stop and a pause do not.")
CFG_INT(tick_probe_fps, "tick_probe_fps", "dev", 0, 0, 1000, "VOTVCOOP_TICK_PROBE_FPS",
    "With tick_probe: in gameplay r.VSync 0 and t.MaxFPS <n> are held. 0 leaves the cap as it is.")
CFG_FLAG(tick_probe_minimize, "tick_probe_minimize", "dev", false, "VOTVCOOP_TICK_PROBE_MINIMIZE",
    "With tick_probe: 20 s after the world is ready the game's window is minimized for 6 s without taking the focus, "
    "once, each edge logged.")
CFG_FLAG(tick_probe_walk, "tick_probe_walk", "dev", false, "VOTVCOOP_TICK_PROBE_WALK",
    "With tick_probe: only the seconds in which the other player's body moves count to the verdict, so the run lasts until a "
    "minute of walking is measured.")
CFG_INT(tick_probe_turn, "tick_probe_turn", "dev", 0, 0, 720, "VOTVCOOP_TICK_PROBE_TURN",
    "With tick_probe, on a peer that sees another: its view's yaw sweeps at <n> degrees a second, 40 degrees each side "
    "of the bearing to the other player's head, and before each world tick every shown name plate's last written place is "
    "set beside the head projected again (frames in which the head moved on the screen). Only seconds with such a frame "
    "then count to the verdict, which takes 20 of them; 15 s beside another player with no plate in view are INVALID. "
    "0 is off.")
CFG_FLAG(tick_probe_held, "tick_probe_held", "dev", false, "VOTVCOOP_TICK_PROBE_HELD",
    "With tick_probe: the verdict waits for 600 moving samples of the prop in another player's hand, and is said as soon "
    "as they are there; INVALID, with their count, when 240 s of gameplay bring no verdict.")
CFG_FLAG(held_step_off, "held_step_off", "dev", false, "VOTVCOOP_HELD_STEP_OFF",
    "Developer red arm of the slide of a prop in another player's hand (coop/props/remote_prop): never set. An ordinary "
    "held prop snaps to each pose, so above 60 frames a second it stands still on the frames between two of them and "
    "tick_probe's verdict must fail.")
