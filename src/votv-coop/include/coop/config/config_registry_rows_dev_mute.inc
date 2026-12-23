// coop/config/config_registry_rows_dev_mute.inc -- the [dev] rows of the mute drill (coop/dev/mute_drill): the arm, its
// reds and which life of client A this process is. Included by config_registry_rows_dev_siblings.inc at its end. The
// entry forms are config_registry_rows.inc's.

CFG_ENUM(mute_drill, "mute_drill", "dev", "off", "off|on|picture", "VOTVCOOP_MUTE_DRILL",
    "Drill of the mute and of the permission to hide one's nameplate (every peer, 'rig: VERDICT mute-drill "
    "PASS|FAIL|INVALID' from the host alone; the run sets voice.enabled=1, voice.test_tone=1, voice.mode=ptt and "
    "drill_cursor=1, and a window of 1024x768): on runs the host, the client that leaves and comes back once and the late "
    "joiner; picture runs the host and one client and shoots the pause screen, the card, the mute window and the ban "
    "window. Its mutes end by themselves; the host lifts a client's mute and returns its permission once it knows the "
    "client's id (the first client's when it arms, the late joiner's when it has joined) and again at every ending.")
CFG_ENUM(mute_drill_red, "mute_drill_red", "dev", "off", "off|gate|plate", "VOTVCOOP_MUTE_DRILL_RED",
    "Developer red arm of mute_drill (never set; two peers, the run ends after its first leg). gate: a muted player's "
    "chat line and voice pass the host, so the line must reach the host's chat and FAIL. plate: the host draws a plate as "
    "asked whatever the permission says, so A's plate stays hidden after the denial and FAIL.")
CFG_ENUM(mute_drill_life, "mute_drill_life", "dev", "1", "1|2", "VOTVCOOP_MUTE_DRILL_LIFE",
    "Which life of the drill's first client this process is: the rig sets 2 when it restarts that client after the line "
    "'mute-drill: REJOIN A'.")
