// coop/config/config_registry_rows_dev_holidays.inc -- the [dev] rows of the holidays drill (coop/dev/holiday_drill): the drill and
// its two red arms. Included by config_registry_rows_dev_siblings.inc after the claims rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(holiday_drill, "holiday_drill", "dev", "off", "off|join|broom|atv", "VOTVCOOP_HOLIDAY_DRILL",
    "Drill (BOTH peers, the same value; one client; the host's world.holidays left at auto): the host forces the opposite of its own "
    "date's holidays for the session, and the client judges at an event, said as 'rig: VERDICT holiday-<arm> PASS|FAIL|INVALID -- "
    "<why>'; a bound says only INVALID. join: the client's four holiday flags, read at its world-ready, equal the host's set. broom: "
    "the host (sandbox mode, halloween in the set) spawns a witch broom; at the post of the mirror's own check on the client the "
    "broom is alive, not ended by its story-mode or halloween check. atv: the client's ATV holds the set's april1st at world-ready. Reds: "
    "holiday_sync_off on the client in join and broom, holiday_atv_off on the client in atv.")
CFG_FLAG(holiday_sync_off, "holiday_sync_off", "dev", false, "VOTVCOOP_HOLIDAY_SYNC_OFF",
    "Developer red arm of the holidays drill's join and broom legs (the CLIENT): never set. The client's setJolly runs the game's own "
    "date logic instead of taking the host's set, and the leg says FAIL.")
CFG_FLAG(holiday_atv_off, "holiday_atv_off", "dev", false, "VOTVCOOP_HOLIDAY_ATV_OFF",
    "Developer red arm of the holidays drill's atv leg (the CLIENT): never set. An ATV keeps the april1st its own date gave it, and "
    "the leg says FAIL.")
