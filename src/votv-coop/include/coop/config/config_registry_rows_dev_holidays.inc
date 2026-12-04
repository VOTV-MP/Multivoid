// coop/config/config_registry_rows_dev_holidays.inc -- the [dev] rows of the holidays drill (coop/dev/holiday_drill): the drill and
// its two red arms. Included by config_registry_rows_dev_siblings.inc after the claims rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(holiday_sync_off, "holiday_sync_off", "dev", false, "VOTVCOOP_HOLIDAY_SYNC_OFF",
    "Developer red arm of the holidays drill's join and broom legs (the CLIENT): never set. The client's setJolly runs the game's own "
    "date logic instead of taking the host's set, and the leg says FAIL.")
CFG_FLAG(holiday_atv_off, "holiday_atv_off", "dev", false, "VOTVCOOP_HOLIDAY_ATV_OFF",
    "Developer red arm of the holidays drill's atv leg (the CLIENT): never set. An ATV keeps the april1st its own date gave it, and "
    "the leg says FAIL.")
