// coop/config/config_registry_rows_dev_rows.inc -- the [dev] rows of the four creature rows' drill and its reds,
// included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_STRING(rows_drill, "rows_drill", "dev", "", "VOTVCOOP_ROWS_DRILL", false,
    "Autonomous drill (every peer, VOTVCOOP_CAN_DIR on each; MUTATES the world: creatures stood and moved): what a "
    "guest's copy of the Krampus, the Duende, the goreSlither and the antibreather does beside the host's creature. "
    "off (or empty) is no drill; on is krampus, duende, slither, crouch and antibreather in order (two players); or a "
    "list of steps parted by commas or +; follower, not part of on, judges the following Ariral beside a guest (one "
    "punch, none while they lie, the thing they hold taken, their food eaten) and what a player who joins again has, "
    "with --rejoin --rejoin-marker 'rows: the follower stands for the rejoin'; "
    "join is the joiner's arm, three players: it needs --clients 2 --rejoin "
    "--rejoin-role client2 --rejoin-marker 'rows: the join arm stands'. gunthief, not part of on, judges the Ariral "
    "that steals the gun; rows_drill_gunthief names how far it goes. The host says "
    "`rig: VERDICT rows PASS|FAIL|INVALID`. Read by coop/dev/rows_drill.h.")
CFG_ENUM(rows_drill_gunthief, "rows_drill_gunthief", "dev", "all", "own|take|hand|follow|slap|all|keep|held|alone",
    "VOTVCOOP_ROWS_DRILL_GUNTHIEF",
    "The last part of the rows drill's gunthief step to run (HOST): own (the guest's game bears no thief of its own), "
    "take (the gun goes with the thief on the guest), hand (a gun in the guest's hand is asked for), follow (a gun "
    "the guest carries by E is followed, and taken once let go of), slap (the punch on a guest is heard by them "
    "alone), all (the same after a rejoin: --rejoin --rejoin-marker 'rows: the gun thief stands for the rejoin'). "
    "keep is an arm of its own, with the same --rejoin: a gun the thief cannot reach stays in the guest's hand. held "
    "has no thief: the host's copy of the gun in the hand of a guest who stands, crouches and walks. alone "
    "is the arm of a host with no guest, one peer: the gun is taken out of the host's hand.")
CFG_FLAG(krampus_stab_off, "krampus_stab_off", "dev", false, "VOTVCOOP_KRAMPUS_STAB_OFF",
    "Developer red arm of the rows drill: never set. On the HOST the Krampus's stab is left as the game makes it, on "
    "the player he last hunted, whoever walked into him.")
