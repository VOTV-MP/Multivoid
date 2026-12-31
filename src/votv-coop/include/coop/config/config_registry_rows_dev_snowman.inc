// coop/config/config_registry_rows_dev_snowman.inc -- the [dev] rows of the snowman drill and its red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(snowman_drill, "snowman_drill", "dev", false, "VOTVCOOP_SNOWMAN_DRILL",
    "Drill (the host and one guest, set on both, on a fresh host world, which it MUTATES): a snowman is one for both. The host "
    "stands one before the guest joins; then the guest's look of it, a snowball's size grown by each side, and the guest's "
    "press, growth, decoration and break are each judged on both sides. rig: VERDICT snowman, said by the host. Steps: "
    "coop/dev/snowman_drill.h.")
CFG_FLAG(snowman_ask_off, "snowman_ask_off", "dev", false, "VOTVCOOP_SNOWMAN_ASK_OFF",
    "Developer red arm of the snowman drill (the GUEST): never set. A guest's press of a rolling snowball and its growth, "
    "decoration and break of a snowman run on its copy alone, so the drill must say FAIL (the press was not asked).")
CFG_FLAG(snowman_standing_off, "snowman_standing_off", "dev", false, "VOTVCOOP_SNOWMAN_STANDING_OFF",
    "Developer red arm of the snowman drill (the HOST): never set. A snowman that stood before the host's session is not "
    "enrolled, so the drill must say FAIL (it took no element id, and a joiner would have none).")
CFG_FLAG(snowman_spent_kept, "snowman_spent_kept", "dev", false, "VOTVCOOP_SNOWMAN_SPENT_KEPT",
    "Developer red arm of the snowman drill (the GUEST): never set. A guest keeps a decoration's item it put away before the "
    "host's answer, so the drill says FAIL at that leg, runs the legs after it and says FAIL at the end.")
CFG_FLAG(snowball_clamp_off, "snowball_clamp_off", "dev", false, "VOTVCOOP_SNOWBALL_CLAMP_OFF",
    "Developer red arm of the snowman drill (the HOST): never set. The host takes a guest's report of its snowball's size "
    "whole, so the drill must say FAIL (a report ten times the size grew the host's snowball by all of it).")
CFG_FLAG(snowball_report_off, "snowball_report_off", "dev", false, "VOTVCOOP_SNOWBALL_REPORT_OFF",
    "Developer red arm of the snowman drill (the GUEST): never set. A guest that rolls a snowball does not report the size its "
    "roll gave it, so the drill must say FAIL (the host's snowball kept its size).")
