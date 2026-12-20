// coop/config/config_registry_rows_dev_lightning.inc -- the [dev] rows of the lightning strike lane
// (coop/world/weather_lightning): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(lightning_hook_off, "lightning_hook_off", "dev", false, "VOTVCOOP_LIGHTNING_HOOK_OFF",
    "Developer red arm of the lightning drill (the HOST): never set. The host's post hook on FinishSpawningActor is not "
    "installed, so no strike reaches a client and the drill must say FAIL (coop/world/weather_lightning).")
CFG_ENUM(lightning_drill, "lightning_drill", "dev", "off", "off|run", "VOTVCOOP_LIGHTNING_DRILL",
    "Drill (BOTH peers): a lightning bolt a Blueprint spawns reaches the clients. The host spawns three height analyzers "
    "(the weather's and the church's bolt), 3 s apart, each sure to strike; slot 1 counts the strikes that appear in its world. The host "
    "says `rig: VERDICT lightning PASS|FAIL|INVALID`: PASS when slot 1 saw every strike the host saw; a bound passing "
    "says INVALID. Red lightning_hook_off. Lines tagged [LIGHTNING-DRILL].")
