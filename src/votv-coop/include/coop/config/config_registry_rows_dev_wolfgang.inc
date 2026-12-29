// coop/config/config_registry_rows_dev_wolfgang.inc -- the [dev] rows of Wolfgang's drill (coop/dev/wolfgang_drill.h) and
// its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(wolfgang_drill, "wolfgang_drill", "dev", "off", "off|play|join", "VOTVCOOP_WOLFGANG_DRILL",
    "Drill of Wolfgang, the cave centipede (the host and client 1; `rig: VERDICT wolfgang`). play -- the host's stands "
    "once on the guest with its whole body behind it and hunts nothing there, the guest's own cave bears none, its "
    "young come once each, and a copy's body goes with it. join -- one that stood before the guest came is "
    "there with its body. It MUTATES the world.")
CFG_ENUM(wolfgang_red, "wolfgang_red", "dev", "off", "off|body|end", "VOTVCOOP_WOLFGANG_RED",
    "Developer red arm of Wolfgang's drill, for the CLIENT (FAIL). body -- the copy's begin play is refused, so it has "
    "no body; end -- its end is refused, so the body stays behind. Its other reds: births_red=host on the host (the "
    "birth is not shared), births_red=guest and mirror_brain_red=centipedeHead_C on the client.")
