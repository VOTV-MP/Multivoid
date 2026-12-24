// coop/config/config_registry_rows_dev_vacuum.inc -- the [dev] rows of a client's vacuum (coop/props/prop_act_host): its drill
// and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_act_parked_off, "prop_act_parked_off", "dev", false, "VOTVCOOP_PROP_ACT_PARKED_OFF",
    "Developer red arm of the vacuum drill (host): never set. A prop a client's own row drives does not count as driven, as "
    "before, so that client's take of it is refused and the drill must say FAIL (coop/props/prop_act_host).")
CFG_ENUM(vacuum_drill, "vacuum_drill", "dev", "off", "off|run", "VOTVCOOP_VACUUM_DRILL",
    "Drill (the host and slot 1): a client's vacuum takes what it pulls in. The host puts a screwdriver before slot 1, whose "
    "vacuum pulls it to the eye and asks for it. The host says `rig: VERDICT vacuum PASS|FAIL|INVALID`: PASS when the prop is "
    "gone on both, FAIL when it came to the eye and still stands. Red prop_act_parked_off. Lines tagged [VACUUM-DRILL].")
