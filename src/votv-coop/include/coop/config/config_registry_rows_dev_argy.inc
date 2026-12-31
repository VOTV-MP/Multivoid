// coop/config/config_registry_rows_dev_argy.inc -- the [dev] rows of the shrimp ritual's spawner (coop/world/argy_spawner):
// its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(argy_spawner_off, "argy_spawner_off", "dev", false, "VOTVCOOP_ARGY_SPAWNER_OFF",
    "Developer red arm of the argy drill (the HOST): never set. The spawner is never served the nearest player, so its "
    "reads of player 0 stay the host's own body and the drill must say FAIL (no argy while the client stands at the "
    "ritual and the host is far).")
CFG_ENUM(argy_drill, "argy_drill", "dev", "off", "off|run|no_row", "VOTVCOOP_ARGY_DRILL",
    "Drill (BOTH peers), the shrimp ritual's spawner (coop/world/argy_spawner): the host lays the five shrimp its script "
    "checks, pinned, and turns the hour to 0; the client walks to the middle shrimp (the director) while the host stays "
    "far. The spawner's tick (every 10 s) must spawn one prop_argy facing the client and take the laid shrimp, the "
    "client must see the same, and its own spawner ticks must have been refused. The host says `rig: VERDICT argy "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. no_row (BOTH): spawn_authority leaves the spawner's tick row "
    "out, so the client's own tick runs and the drill must say FAIL. Lines tagged [ARGY-DRILL].")
