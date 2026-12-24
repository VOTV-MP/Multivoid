// coop/config/config_registry_rows_dev_hound.inc -- the [dev] rows of the fossilhound's dig-out and hit sound
// (coop/creatures/hound_sync): the drill and its red arms. Included by config_registry_rows_dev_siblings.inc at its end,
// so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(hound_sync_off, "hound_sync_off", "dev", false, "VOTVCOOP_HOUND_SYNC_OFF",
    "Developer red arm of the hound drill (BOTH peers): never set. A client's copy of a fossilhound shows from its birth "
    "and its hits are silent there, as before, and the drill must say FAIL (coop/creatures/hound_sync).")
CFG_FLAG(hound_join_off, "hound_join_off", "dev", false, "VOTVCOOP_HOUND_JOIN_OFF",
    "Developer red arm of the hound drill's join arm (the host): never set. A joiner is not told of the hounds already out "
    "of the ground, so its copy stays hidden and the drill must say FAIL.")
CFG_ENUM(hound_drill, "hound_drill", "dev", "off", "off|run|join", "VOTVCOOP_HOUND_DRILL",
    "Drill (BOTH peers): a fossilhound digs out and is heard alike. run: the host drops one 25 m over slot 1's side, hits it "
    "three times once it is out, and slot 1 says whether its copy was hidden first, showed after and sounded three times. "
    "join: the hound is out before slot 1 is, whose copy must show. The host says `rig: VERDICT hound PASS|FAIL|INVALID`; a "
    "bound says INVALID. Reds hound_sync_off and hound_join_off. Lines tagged [HOUND-DRILL].")
