// coop/config/config_registry_rows_dev_lake_glow.inc -- the [dev] rows of the lake glow lane: its drill and its red arms.
// Included by config_registry_rows_dev.inc after the sleep lane's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(lake_glow_drill, "lake_glow_drill", "dev", "off", "off|glow|join|roll", "VOTVCOOP_LAKE_GLOW_DRILL",
    "Drill (every peer), the lake glow is the host's (coop/dev/lake_glow_drill.h). glow: the host turns its glow on and "
    "slot 1's copy must read on. join: the same with the glow on before slot 1 joins. roll: slot 1's own roll of the "
    "glow must be refused. The host says 'rig: VERDICT lakeglow PASS|FAIL|INVALID'. glow and join MUTATE the world.")
CFG_FLAG(lake_glow_off, "lake_glow_off", "dev", false, "VOTVCOOP_LAKE_GLOW_OFF",
    "Developer red of the lake glow drill's glow arm (the host): the host's lake glow is not sent, so a "
    "client's copy keeps its own state when the host's glow turns on (coop/interactables/interactable_sync).")
CFG_FLAG(lake_glow_roll_off, "lake_glow_roll_off", "dev", false, "VOTVCOOP_LAKE_GLOW_ROLL_OFF",
    "Developer red of the lake glow drill's roll arm (a client): the gamemode's ticker_lakemonsert is left out of the "
    "spawn authority's table, so a client rolls its own glow, as before (coop/world/spawn_authority).")
