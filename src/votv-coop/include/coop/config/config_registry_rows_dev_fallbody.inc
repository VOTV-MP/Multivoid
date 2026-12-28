// coop/config/config_registry_rows_dev_fallbody.inc -- the [dev] rows of the body saucer's falling body: its drill and red
// arm. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(falling_body_off, "falling_body_off", "dev", false, "VOTVCOOP_FALLING_BODY_OFF",
    "Developer red arm of the falling body drill (the HOST): never set. The body saucer's falling body is off the shared "
    "actors' list and falls on the host alone, as before: the drill must say FAIL.")
CFG_ENUM(falling_body_drill, "falling_body_drill", "dev", "off", "off|run", "VOTVCOOP_FALLING_BODY_DRILL",
    "Drill (BOTH peers; MUTATES the world: a body lands on the ground and leaves what it drops): the body saucer's falling "
    "body reaches a guest. The host runs fallbody_0 through the eventer and has its saucer deploy, as a player in its box "
    "would. Slot 1 must hold one copy of the body, the copy must fall and must end with the host's. The host says "
    "`rig: VERDICT fallbody PASS|FAIL|INVALID`; a bound passing says INVALID. Red falling_body_off. Lines tagged "
    "[FALLBODY-DRILL].")
