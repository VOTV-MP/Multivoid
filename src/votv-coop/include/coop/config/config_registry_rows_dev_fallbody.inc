// coop/config/config_registry_rows_dev_fallbody.inc -- the [dev] rows of the body saucer's falling body
// (coop/creatures/npc_world_enum): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(falling_body_off, "falling_body_off", "dev", false, "VOTVCOOP_FALLING_BODY_OFF",
    "Developer red arm of the falling body drill (the HOST): never set. The body saucer's falling body is left out of the "
    "catch and falls on the host alone, as before: the drill must say FAIL.")
CFG_ENUM(falling_body_drill, "falling_body_drill", "dev", "off", "off|run", "VOTVCOOP_FALLING_BODY_DRILL",
    "Drill (BOTH peers): the body saucer's falling body reaches every player. The host runs fallbody_0 through the eventer and "
    "deploys its saucer (forceDeploy, as a player in its box would); "
    "once the saucer's falling body stands on the host, slot 1 must hold a copy. The host says `rig: VERDICT fallbody "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. Red falling_body_off. Lines tagged [FALLBODY-DRILL].")
