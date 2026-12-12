// coop/config/config_registry_rows_dev_world_kind.inc -- the [dev] row of the world-kind probe
// (coop/dev/world_kind_probe.h). Included by config_registry_rows_dev_siblings.inc at its end, as
// _dev_host_window.inc is, so the row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(world_kind_probe, "world_kind_probe", "dev", false, "VOTVCOOP_WORLD_KIND_PROBE",
    "Probe (read-only, any peer): at each world's gamemode begin play, once it has run, logs one 'world_kind_probe:' line "
    "naming the world, the gamemode the world itself holds as its authority (read from the world, not from the mod's "
    "singleton) and its class chain, whether the gamemode says it is the main menu, whether that name carries 'ntitled' "
    "(the rule world_identity classifies a world as gameplay by), and the game mode ordinal. For deciding what a map that "
    "is not an untitled one is to the mod. Changes nothing.")
