// coop/config/config_registry_rows_dev_puppet_gravgun.inc -- the [dev] rows of the puppet gravity gun drill: the drill and
// its red arm. Included by config_registry_rows_dev.inc after the event cue rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(puppet_gravgun_off, "puppet_gravgun_off", "dev", false, "VOTVCOOP_PUPPET_GRAVGUN_OFF",
    "Developer red arm of the puppet gravity gun drill: never set. A puppet's gravity gun component ticks here as the "
    "game wrote it, and shoots for this machine's player.")
CFG_FLAG(puppet_gravgun_drill, "puppet_gravgun_drill", "dev", false, "VOTVCOOP_PUPPET_GRAVGUN_DRILL",
    "Drill, the puppet gravity gun; set on BOTH peers of a session. Each peer watches the tick of the gravity gun "
    "components that belong to another player's puppet: FAIL at the first one that runs, PASS at the fifth refused. "
    "'rig: VERDICT puppet-gravgun PASS|FAIL' on each peer. Red arm: puppet_gravgun_off on one peer.")
