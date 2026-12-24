// coop/config/config_registry_rows_dev_frame.inc -- the [dev] rows of the frame's callback (harness/pump.h).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(phase_scope_held, "phase_scope_held", "dev", false, "VOTVCOOP_PHASE_SCOPE_HELD",
    "Developer red arm of the frame's phase scopes: never set. The outermost quiet scope keeps the frame's mutex for its "
    "whole length, so no session tick runs inside a menu join's waits and the join's watchdog fails it by name.")
CFG_FLAG(frame_step_off, "frame_step_off", "dev", false, "VOTVCOOP_FRAME_STEP_OFF",
    "Developer red arm of the frames between two ticks (coop/session/frame_step): never set. A frame without a tick does "
    "nothing, so above 60 frames a second what the mod shows stands still on it and tick_probe's verdict must fail.")
