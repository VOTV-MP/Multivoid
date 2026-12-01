// coop/config/config_registry_rows_dev_weather.inc -- the [dev] rows of the weather lane: its diagnostics, and the black fog drill and its
// red arm. Included by config_registry_rows_dev.inc at the place these rows stood, so each keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(weather_observer_log, "weather_observer_log", "dev", false, nullptr,
    "Diagnostic logging for the weather sync observers.")
CFG_FLAG(weather_probe, "weather_probe", "dev", false, nullptr,
    "Diagnostic probe block for the weather subsystem.")
CFG_FLAG(blackfog_drill, "blackfog_drill", "dev", false, "VOTVCOOP_BLACKFOG_PROBE",
    "Drill (BOTH peers, with VOTVCOOP_CAN_DIR on both): once the client's world is up the host rolls the black fog "
    "(mainGamemode spawnBlackFog) and the client must hold a black fog of its own: 'rig: VERDICT blackfog "
    "PASS|FAIL|INVALID', said by the host; FAIL when the host's fog ended and the client never held one. Red arm: "
    "blackfog_lane_off.")
CFG_FLAG(blackfog_lane_off, "blackfog_lane_off", "dev", false, "VOTVCOOP_BLACKFOG_LANE_OFF",
    "Developer red arm of the black fog drill: never set; on the host. The host's weather state never carries the black "
    "fog bit, so no client makes its own: the drill must say 'rig: VERDICT blackfog FAIL'.")
