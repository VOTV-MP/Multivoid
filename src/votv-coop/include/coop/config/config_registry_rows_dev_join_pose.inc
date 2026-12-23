// coop/config/config_registry_rows_dev_join_pose.inc -- the [dev] rows of a joiner's settle under a stream of host births
// (coop/session/world_load_episode): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc at its end,
// so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(join_settle_mirrors, "join_settle_mirrors", "dev", false, "VOTVCOOP_JOIN_SETTLE_MIRRORS",
    "Developer red arm of the join pose drill, set on the joiner: never set. The settle count after the snapshot takes the host's "
    "mirrors too, as before, so a rain holds a joiner's pose back: the drill must say FAIL.")
CFG_ENUM(join_pose_drill, "join_pose_drill", "dev", "off", "off|rain", "VOTVCOOP_JOIN_POSE_DRILL",
    "Drill (the host, three players): the host begins a 300 s flesh rain once slot 1 is in, and times slot 2 from its world-ready to "
    "its first pose. The rain must be falling at both ends. `rig: VERDICT join_pose PASS` within 15 s, FAIL past 45 s or "
    "between, INVALID when the rain or slot 2 went. Red join_settle_mirrors. Lines tagged [JOINPOSE].")
