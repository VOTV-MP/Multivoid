// coop/config/config_registry_rows_dev_virus.inc -- the [dev] row of the virus signal screens' drill
// (coop/dev/virus_drill.h). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(virus_drill, "virus_drill", "dev", "off", "off|measure", "VOTVCOOP_VIRUS_DRILL",
    "Drill (the host and client 1; `rig: VERDICT virus-screens`): the host runs its desk's virus event, and each peer says "
    "how many of the desk's 14 death screens are visible at each change; the guest must reach 14 and end at 0. It MUTATES "
    "the world.")
