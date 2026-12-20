// coop/config/config_registry_rows_dev_possessor.inc -- the [dev] rows of the kerfus possessor's refusal
// (coop/world/spawn_authority): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(possessor_rows_off, "possessor_rows_off", "dev", false, "VOTVCOOP_POSSESSOR_ROWS_OFF",
    "Developer red arm of the possessor drill (BOTH peers): never set. spawn_authority leaves kerfusPossessor_C's "
    "possssss and manualSpawnMurderfur out, so a client's copy rolls its own possessions and digs its own murderfur and the "
    "drill must say FAIL.")
CFG_ENUM(possessor_drill, "possessor_drill", "dev", "off", "off|run", "VOTVCOOP_POSSESSOR_DRILL",
    "Drill (BOTH peers): a client's kerfus possessor digs and possesses nothing. Slot 1 runs its own copy's "
    "manualSpawnMurderfur and possssss; both must be refused and no murderfur dig may stand on slot 1 10 s on. The host says "
    "`rig: VERDICT possessor PASS|FAIL|INVALID`; a bound passing says INVALID. Red possessor_rows_off. Lines tagged "
    "[POSSESSOR-DRILL].")
