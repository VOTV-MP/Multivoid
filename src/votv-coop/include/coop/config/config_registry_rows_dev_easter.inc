// coop/config/config_registry_rows_dev_easter.inc -- the [dev] row of the Easter event's drill (coop/dev/easter_drill.h).
// Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(easter_drill, "easter_drill", "dev", "off", "off|run", "VOTVCOOP_EASTER_DRILL",
    "Drill of the Easter event (`rig: VERDICT easter`): the host and client 1, client 1 rejoined once "
    "(VOTVCOOP_CAN_DIR). run needs a fresh story world with enableHolidays=1 and world.holidays=easter, whose host has "
    "not had the Easter achievement; it cancels that achievement on both. It MUTATES the world.")
