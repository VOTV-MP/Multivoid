// coop/config/config_registry_rows_dev_hexpillar.inc -- the [dev] rows of the basalt pillars' drill
// (coop/dev/hexpillar_drill.h) and its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(hexpillar_drill, "hexpillar_drill", "dev", "off", "off|play|join", "VOTVCOOP_HEXPILLAR_DRILL",
    "Drill of the basalt pillars (the host and client 1; `rig: VERDICT hexpillar`). play -- a stone the host digs up is one "
    "pillar on both games, grows on both, survives an explosion on the guest's screen alone, takes a swing high up its side "
    "from the guest, and the guest's axe breaks it for both. join -- with births_red=host on the host: a pillar that stood "
    "before the guest came is on its game once, at the host's height. It MUTATES the world.")
CFG_ENUM(hexpillar_red, "hexpillar_red", "dev", "off", "off|grow|gate|claim|foot|walk|birth", "VOTVCOOP_HEXPILLAR_RED",
    "Developer red arm of the pillars' drill (FAIL). play: grow -- the host sends no growth; gate -- damage runs on the "
    "guest's copy; claim -- the guest's swing is not asked of the host; foot -- the host judges a swing high up the pillar "
    "to its foot. join: walk -- what stood before the session is not shared; birth -- a pillar is sent without its growth.")
