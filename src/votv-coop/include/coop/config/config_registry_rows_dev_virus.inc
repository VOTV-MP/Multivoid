// coop/config/config_registry_rows_dev_virus.inc -- the [dev] rows of the virus signal's screens: the lane's red arm
// (coop/interactables/virus_screens) and the drill (coop/dev/virus_drill.h). Included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(virus_red, "virus_red", "dev", "none", "none|begin|end|owed|join", "VOTVCOOP_VIRUS_RED",
    "Developer red arm: never set. Leaves one part of a virus signal's screens out: begin or end a client's own, owed a "
    "client's wait for the widget's chain before its end, join the host's begin to a joiner. It acts only in a process "
    "the test rig started. The virus drill's step for it must FAIL.")

CFG_ENUM(virus_drill, "virus_drill", "dev", "off", "off|measure|run", "VOTVCOOP_VIRUS_DRILL",
    "Drill (the host and client 1; `rig: VERDICT virus-screens`): the host runs its desk's virus event, and each peer says "
    "how many of the desk's 14 death screens are visible at each change. measure: the guest must reach 14 and end at 0. "
    "run (a rejoin of the guest): the screens and the end, a late begin, a guest who leaves and one who joins during an "
    "event. It MUTATES the world.")
