// coop/config/config_registry_rows_dev_boar_war.inc -- the [dev] rows of the fossil boar war's rumble
// (coop/world/boar_war_sync): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(boar_war_rumble_off, "boar_war_rumble_off", "dev", false, "VOTVCOOP_BOAR_WAR_RUMBLE_OFF",
    "Developer red arm of the boar war drill (BOTH peers): never set. The boar war's two sounds and camera shake play "
    "for the host alone, as before, and the drill must say FAIL (coop/world/boar_war_sync).")
CFG_ENUM(boar_war_drill, "boar_war_drill", "dev", "off", "off|run", "VOTVCOOP_BOAR_WAR_DRILL",
    "Drill (BOTH peers): the fossil boar war's rumble plays for every player. The host spawns the boar war 20 m from its "
    "player and waits 8 s; slot 1 counts the host's rumbles it played. The host says `rig: VERDICT boarwar "
    "PASS|FAIL|INVALID`: PASS when slot 1 played one; a bound passing says INVALID. Red boar_war_rumble_off. Lines "
    "tagged [BOARWAR-DRILL].")
