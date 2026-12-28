// coop/config/config_registry_rows_dev_firetank.inc -- the [dev] rows of the Firetank's drill and its red arms. Included by
// config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(firetank_drill, "firetank_drill", "dev", "off", "off|live|join", "VOTVCOOP_FIRETANK_DRILL",
    "Drill (host and slot 1), the Firetank reaches a guest (coop/dev/firetank_drill.h). live: slot 1 sees the host's box fall "
    "and the one Firetank out of it, sees its flame, and burns by it. join: a Firetank the host's lane never saw born stands "
    "with its flame on as slot 1 joins, and slot 1 has it once, burning. The host says 'rig: VERDICT firetank'. MUTATES the "
    "world; slot 1 can die.")
CFG_ENUM(firetank_red, "firetank_red", "dev", "off", "off|birth|flame|burn|walk", "VOTVCOOP_FIRETANK_RED",
    "Red arms of the Firetank's drill, on the host. birth: a copy's birth carries neither the box's fall nor the flame. "
    "flame: the flame's switch is not sent. burn: its ignite of a guest is not delivered. walk: what stands is not enrolled "
    "at a join.")
