// coop/config/config_registry_rows_dev_helper.inc -- the [dev] rows of the helper drill (coop/dev/helper_drill): its arm
// and its red. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(helper_drill, "helper_drill", "dev", "off", "off|run", "VOTVCOOP_HELPER_DRILL",
    "Drill of what a helper of the host may do (every peer: the host and two clients, the second of which the run "
    "restarts once after the line 'helper-drill: REJOIN G2'; the host alone says 'rig: VERDICT helper-drill "
    "PASS|FAIL|INVALID'). The host gives both clients rights; the first may not kick the second, lift the host's mute of "
    "them, or send them to the crematorium while they help the host; it may once the host has cleared their rights, and "
    "not after the host gives them one back while the trip flies. The host takes back every right and mute at every end.")
CFG_FLAG(helper_guard_off, "helper_guard_off", "dev", false, "VOTVCOOP_HELPER_GUARD_OFF",
    "Developer red arm of helper_drill: never set (HOST). 1 makes the host treat nobody as a helper, so the first client "
    "kicks the second and the drill must FAIL. It acts only in a process the test rig started.")
