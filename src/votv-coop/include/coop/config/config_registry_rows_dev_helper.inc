// coop/config/config_registry_rows_dev_helper.inc -- the [dev] rows of the helper drill (coop/dev/helper_drill): its
// arms, their reds and the forged pose. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms
// are config_registry_rows.inc's.

CFG_ENUM(helper_drill, "helper_drill", "dev", "off", "off|run|bringfloor", "VOTVCOOP_HELPER_DRILL",
    "Drill of what a helper of the host may do (every peer: the host and two clients; the host alone says 'rig: VERDICT "
    "helper-drill PASS|FAIL|INVALID'). run: the second client is restarted once after the line 'helper-drill: REJOIN "
    "G2'; the host gives both clients rights; the first may not kick the second, lift the host's mute of them, or send "
    "them to the crematorium while they help the host; it may once the host has cleared their rights, and not after the "
    "host gives them one back while the trip flies. bringfloor: the host asks its floor test about six places, then the "
    "first client brings the second to the gate; with helper_pose_forge set it first claims a false place, is refused, "
    "and brings at once after. The host takes back every right and mute at every end.")
CFG_ENUM(helper_pose_forge, "helper_pose_forge", "dev", "off", "off|under|air", "VOTVCOOP_HELPER_POSE_FORGE",
    "Developer arm of helper_drill=bringfloor: the first client claims a place 500 m under it (under) or 50 m above it "
    "(air) while the drill says so, its body staying put. It acts only in a process the test rig started.")
CFG_FLAG(bring_floor_off, "bring_floor_off", "dev", false, "VOTVCOOP_BRING_FLOOR_OFF",
    "Developer red arm of helper_drill=bringfloor: never set (HOST). 1 makes the host take a guest's claimed place as it "
    "stands, so a forged claim sends the second client under the world and the drill must FAIL. It acts only in a "
    "process the test rig started.")
CFG_FLAG(helper_guard_off, "helper_guard_off", "dev", false, "VOTVCOOP_HELPER_GUARD_OFF",
    "Developer red arm of helper_drill: never set (HOST). 1 makes the host treat nobody as a helper, so the first client "
    "kicks the second and the drill must FAIL. It acts only in a process the test rig started.")
