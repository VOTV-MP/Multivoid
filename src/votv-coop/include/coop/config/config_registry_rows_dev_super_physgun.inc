// coop/config/config_registry_rows_dev_super_physgun.inc -- the [dev] rows of the super physgun's drill
// (coop/dev/super_physgun_drill), included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(super_physgun_drill, "super_physgun_drill", "dev", false, "VOTVCOOP_SUPER_PHYSGUN_DRILL",
    "Drill (the host and slot 1, a world that is not Sandbox): each peer makes a super physgun beside itself. The gun must go and "
    "its End must not run on either. Each says 'rig: VERDICT superphys PASS|FAIL|INVALID'.")
CFG_FLAG(super_physgun_guard_off, "super_physgun_guard_off", "dev", false, "VOTVCOOP_SUPER_PHYSGUN_GUARD_OFF",
    "Developer red: a super physgun the game mode refuses closes the game, as the game wrote it (super_physgun_drill, which "
    "must FAIL and whose process ends).")
