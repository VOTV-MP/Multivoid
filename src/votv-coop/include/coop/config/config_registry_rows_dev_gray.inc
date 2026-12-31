// coop/config/config_registry_rows_dev_gray.inc -- the [dev] rows of the Grays' drill and its red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(gray_drill, "gray_drill", "dev", "off", "off|live|join", "VOTVCOOP_GRAY_DRILL",
    "Drill (host and slot 1), the Grays' event reaches a guest (coop/dev/gray_drill.h). live: the ATV locks for slot 1 as the "
    "event begins, a Gray put on slot 1's body knocks slot 1 down and not the host, and the ATV is free again when the event "
    "ends. join: the ATV is locked before slot 1 joins. The host says 'rig: VERDICT grays'. MUTATES the world.")
CFG_ENUM(gray_red, "gray_red", "dev", "off", "off|touch|lock", "VOTVCOOP_GRAY_RED",
    "Red arms of the Grays' drill, on the host. touch: a guest's touch is not served, so the host is knocked down for it. "
    "lock: the ATV's lock is left out of the host's states.")
