// coop/config/config_registry_rows_dev_ask_stuck.inc -- the [dev] rows of the ask-stuck drill (coop/props/
// prop_act_host): the drill and the red of its changes of places. Included by config_registry_rows_dev_siblings.inc,
// so the rows keep their place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ask_stuck_drill, "ask_stuck_drill", "dev", "off",
    "off|ready|reservation|body|contents|gate|again|swap|turns|switches|pause_signals|pause_mails|pause_host|"
    "pause_rejoin|seed",
    "VOTVCOOP_ASK_STUCK_DRILL",
    "Drill, which host-side cause leaves a guest's asks to take without an answer; set on BOTH peers, to the same value. "
    "The host puts six crowbars in front of the guest, the guest pockets one, then asks for four more while the cause is "
    "held and for one after it is let go; every ask says how it ended and after how long. An ask given up (N) must "
    "have left the host's queue; "
    "a queue full fails at once, and so does a last ask that is not granted. ready: the guest's slot is not "
    "world-ready. reservation: the guest's commit never reaches the host. body: the host has no body for the guest. "
    "contents: a box's contents are still owed to the guest. gate: the guest's join gate is left open, the host says a "
    "join's beacon each second, and nothing but the fast lane may reach the guest. switches: the body cause, the guest "
    "presses two desk lamps, waits for both asks to be given up and takes one crowbar. ask_withdraw_off on the guest "
    "is the red of body, contents and switches. again: nothing "
    "is held; the host leaves to the menu and hosts its save again, and the guest joins again and takes two. swap: as "
    "again, but the guest's process starts a New Game and hosts it, and the other joins, takes two and holds a box. "
    "turns: as swap, then the first host starts a New Game and hosts it in a third session, the other takes two, and "
    "leaves while the host counts its rows. A copy that stands by its key with no element id is taken anyway and "
    "said as U (refused as not ready), D (taken here alone) or K (the host's copy ended with it). pause_signals and "
    "pause_mails: after the first crowbar the guest holds that lane's incoming rows (a HELD line), the host makes 300 "
    "rows, the last two equal, and at 256 waiting the guest takes four crowbars in turn; a take not answered is a FAIL. "
    "Then the host deletes row 1 and one of the equal two, the guest lets go once all 300 rows and both deletes wait, "
    "and PASS is nothing left waiting with rows 2..299 here once each. pause_host: the host holds its signal lane, the "
    "guest makes 257 signals, the last two equal, and takes when the host says so; the host refuses the 257th and has "
    "the guest delete it, the guest leaves, the host lets go alone, and PASS is rows 1..256 there once each. "
    "row_pen_edge_off is the red of pause_host. pause_rejoin: as pause_host until the guest leaves; the host keeps the "
    "rows, the guest joins it again and waits for rows 1..256 once each, the host lets go, and PASS is both lists "
    "still 1..256 once each; row_pen_forward_off is its red. again also saves three signals in the host's "
    "loaded slot before it leaves, and the host says what its lane sent as new after the load. seed: what a joiner is "
    "told of the host's lists, with no crowbar. The host makes 256 signals and 60 mails, the guest leaves and joins "
    "again, and rows are made and removed (every number ending in 3) from its cut until four polls after it is ready: "
    "the guest must hold each row once and no removed one. Then the guest's own signals and a removed mail wait on the "
    "host, it leaves and joins again, and between its cut and its ready the host changes its lists and holds them "
    "away: the guest must get everything once the lists are back, the meadow database too; join_seed_flush_off and "
    "join_seed_owed_off are its reds. Ends on rig: VERDICT ask-stuck PASS|FAIL|INVALID. On a fresh host world: it "
    "MUTATES it.")
CFG_FLAG(row_pen_edge_off, "row_pen_edge_off", "dev", false, "VOTVCOOP_ROW_PEN_EDGE_OFF",
    "Developer red arm of the ask drill's pause_host: never set (HOST). 1 makes the signal lane clear its pen when the "
    "host's last guest leaves too, as at a session's end, so the guest's rows are lost and the arm must FAIL with "
    "\"0 rows here\".")
CFG_FLAG(row_pen_forward_off, "row_pen_forward_off", "dev", false, "VOTVCOOP_ROW_PEN_FORWARD_OFF",
    "Developer red arm of the ask drill's pause_rejoin: never set (HOST). 1 makes the signal lane forward none of its "
    "pen's lines to a joiner, so the guest that joins again gets none of the waiting rows and the arm must FAIL with "
    "\"the lines were not forwarded\".")
CFG_FLAG(row_pen_not_now, "row_pen_not_now", "dev", false, "VOTVCOOP_ROW_PEN_NOT_NOW",
    "Developer red arm of the hostile drill's signal_park: never set (HOST). 1 makes the signal lane answer \"not now\" "
    "where the game refused a row, so the refused row waits in the lane and the drill must FAIL with "
    "\"a refused row waited in the lane\".")
CFG_FLAG(join_seed_flush_off, "join_seed_flush_off", "dev", false, "VOTVCOOP_JOIN_SEED_FLUSH_OFF",
    "Developer red arm of the ask drill's seed arm: never set (HOST). 1 makes the signal and mail lanes tell the ready "
    "peers nothing before a joiner's slot is ready, so a row younger than the last poll reaches the joiner twice and "
    "the leg once must FAIL with rows doubled.")
CFG_FLAG(join_seed_owed_off, "join_seed_owed_off", "dev", false, "VOTVCOOP_JOIN_SEED_OWED_OFF",
    "Developer red arm of the ask drill's seed arm: never set (HOST). 1 makes a list that is away when a joiner is "
    "ready drop the joiner's snapshot and send nothing later, so the leg owed must FAIL with rows missing.")
CFG_FLAG(element_world_end_off, "element_world_end_off", "dev", false, "VOTVCOOP_ELEMENT_WORLD_END_OFF",
    "Red of the ask-stuck drill's swap and turns arms: a world's end keeps its local prop rows and grime decal rows, so "
    "a later session of the same process collides with their ids. Set on BOTH peers.")
