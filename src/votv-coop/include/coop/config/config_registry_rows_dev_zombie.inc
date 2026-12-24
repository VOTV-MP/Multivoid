// coop/config/config_registry_rows_dev_zombie.inc -- the [dev] rows of a zombie's skin and its rise from the ground
// (coop/creatures/zombie_sync): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(zombie_sync_off, "zombie_sync_off", "dev", false, "VOTVCOOP_ZOMBIE_SYNC_OFF",
    "Developer red arm of the zombie drill (BOTH peers): never set. A client's copy of a zombie wears a skin of its own "
    "roll, shows from its birth and never rises, as before, and the drill must say FAIL (coop/creatures/zombie_sync).")
CFG_ENUM(zombie_drill, "zombie_drill", "dev", "off", "off|run|join", "VOTVCOOP_ZOMBIE_DRILL",
    "Drill (BOTH peers): zombies look and rise alike. run: the host drops six over slot 1's side, and slot 1 says of each "
    "copy whether it hid, rose from below and stood up, and its skin. join: the six are up before slot 1 is, whose copies "
    "must show in the host's skins. The host says `rig: VERDICT zombie PASS|FAIL|INVALID`; a bound says INVALID. Red "
    "zombie_sync_off. Lines tagged [ZOMBIE-DRILL].")
