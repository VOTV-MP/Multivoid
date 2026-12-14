// coop/config/config_registry_rows_dev_death.inc -- the [dev] rows of the death drill (coop/dev/death_drill) and its red
// arm. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(death_drill, "death_drill", "dev", "off", "off|deadbit", "VOTVCOOP_DEATH_DRILL",
    "Drill (the host and client 1; `rig: VERDICT death`): a client's death as the others see it. deadbit -- slot 1 "
    "dies by its own kill, which leaves its health: the host must read slot 1 dead before slot 1 is revived (FAIL when "
    "the revive comes first).")
CFG_FLAG(pose_dead_bit_off, "pose_dead_bit_off", "dev", false, "VOTVCOOP_POSE_DEAD_BIT_OFF",
    "Developer red arm (the client) of the deadbit arm: this player's pose carries no dead bit, so the host reads its "
    "life by the health alone and a death that leaves the health is not seen (FAIL).")
