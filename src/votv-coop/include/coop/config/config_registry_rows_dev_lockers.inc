// coop/config/config_registry_rows_dev_lockers.inc -- the [dev] row of what hides in the lockers (coop/world/locker_contents_sync):
// the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(locker_drill, "locker_drill", "dev", "off", "off|on|red", "VOTVCOOP_LOCKER_DRILL",
    "Drill (BOTH peers, with VOTVCOOP_CAN_DIR on both; `rig: VERDICT locker-contents PASS|FAIL|INVALID`, "
    "coop/dev/locker_contents_drill): before the client joins, the host's own dice put a head and a corpse in lockers; the "
    "client must hold the same ones and no other, then a second round while it plays, its own dice refused, and a head spent "
    "by the client's opening gone on both. red: a client rolls its own and drops the host's word, so it must FAIL.")
