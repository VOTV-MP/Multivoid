// coop/config/config_registry_rows_dev_rows.inc -- the [dev] rows of the four creature rows' drill and its reds,
// included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_STRING(rows_drill, "rows_drill", "dev", "", "VOTVCOOP_ROWS_DRILL", false,
    "Autonomous drill (every peer, VOTVCOOP_CAN_DIR on each; MUTATES the world: creatures stood and moved): what a "
    "guest's copy of the Krampus, the Duende, the goreSlither and the antibreather does beside the host's creature. "
    "off (or empty) is no drill; on is krampus, duende, slither, crouch and antibreather in order (two players); or a "
    "list of steps parted by commas or +; join is the joiner's arm, three players: it needs --clients 2 --rejoin "
    "--rejoin-role client2 --rejoin-marker 'rows: the join arm stands'. The host says "
    "`rig: VERDICT rows PASS|FAIL|INVALID`. Read by coop/dev/rows_drill.h.")
CFG_FLAG(krampus_stab_off, "krampus_stab_off", "dev", false, "VOTVCOOP_KRAMPUS_STAB_OFF",
    "Developer red arm of the rows drill: never set. On the HOST the Krampus's stab is left as the game makes it, on "
    "the player he last hunted, whoever walked into him.")
