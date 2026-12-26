// coop/config/config_registry_rows_dev_wisp_hunt.inc -- the [dev] rows of the killer wisp's hunt drill
// (coop/dev/wisp_hunt_drill), included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(wisp_hunt_drill, "wisp_hunt_drill", "dev", false, "VOTVCOOP_WISP_HUNT_DRILL",
    "Drill (the host and slot 1; MUTATES the world): a killer wisp 9 m from slot 1 picks it, with the host beside it. It must "
    "take slot 1, never grab or hurt the host, and be gone after. The host says 'rig: VERDICT wisphunt PASS|FAIL|INVALID', "
    "slot 1 'rig: VERDICT wisphunt-prey PASS|FAIL' by its own death.")
CFG_FLAG(wisp_answer_off, "wisp_answer_off", "dev", false, "VOTVCOOP_WISP_ANSWER_OFF",
    "Developer red (host): the killer wisp's reach question about the host is not answered while it hunts a client, so it "
    "grabs the host who stands near (wisp_hunt_drill).")
CFG_FLAG(wisp_move_off, "wisp_move_off", "dev", false, "VOTVCOOP_WISP_MOVE_OFF",
    "Developer red (host): a killer wisp's picked target is written and not walked to, so it wanders and does not come "
    "(wisp_hunt_drill).")
