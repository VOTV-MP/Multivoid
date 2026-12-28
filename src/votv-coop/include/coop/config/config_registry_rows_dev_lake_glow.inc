// coop/config/config_registry_rows_dev_lake_glow.inc -- the [dev] rows of the lake glow's drill and its red arm. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(lake_glow_drill, "lake_glow_drill", "dev", "off", "off|glow|join|roll", "VOTVCOOP_LAKE_GLOW_DRILL",
    "Drill (host and slot 1), the lake glow is the host's (coop/dev/lake_glow_drill.h). glow: the host turns its glow on and "
    "slot 1's copy must read on. join: the same with the glow on before slot 1 joins. roll: slot 1's own roll of the "
    "glow must be refused. The host says 'rig: VERDICT lakeglow'. glow and join MUTATE the world.")
CFG_FLAG(lake_glow_roll_off, "lake_glow_roll_off", "dev", false, "VOTVCOOP_LAKE_GLOW_ROLL_OFF",
    "Red arm of the lake glow drill's roll arm, on the client: the gamemode's ticker_lakemonsert is left out of the spawn "
    "authority's table, so a client rolls its own glow.")
