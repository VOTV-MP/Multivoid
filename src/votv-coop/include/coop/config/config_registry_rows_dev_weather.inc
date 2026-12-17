// coop/config/config_registry_rows_dev_weather.inc -- the [dev] rows of the weather lane: its diagnostics, and the black fog drill and its
// red arm. Included by config_registry_rows_dev.inc at the place these rows stood, so each keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(weather_observer_log, "weather_observer_log", "dev", false, nullptr,
    "Diagnostic logging for the weather sync observers.")
CFG_FLAG(weather_probe, "weather_probe", "dev", false, nullptr,
    "Diagnostic probe block for the weather subsystem.")
CFG_ENUM(blackfog_drill, "blackfog_drill", "dev", "off", "off|on|midjoin", "VOTVCOOP_BLACKFOG_DRILL",
    "Drill (BOTH peers, with VOTVCOOP_CAN_DIR on both). on: once the client's world is up the host rolls the black fog "
    "(mainGamemode spawnBlackFog); the client must hold a black fog of its own, and when the host's ends the client's own "
    "fade must end its copy with birber->noBirb clear and no eyer_C made: "
    "'rig: VERDICT blackfog PASS|FAIL|INVALID', said by the host, FAIL the moment it is known; the eyes the host's fog "
    "made must show on the client as the owner lane's mirrors. midjoin: the host rolls it as soon as its own world is up, so "
    "the client joins while the fog runs. The run lasts the fog's life. Red arms: blackfog_lane_off, "
    "owner_entity_beginplay_off.")
CFG_FLAG(blackfog_lane_off, "blackfog_lane_off", "dev", false, "VOTVCOOP_BLACKFOG_LANE_OFF",
    "Developer red arm of the black fog drill: never set; on the host. The host's weather state never carries the black "
    "fog bit, so no client makes its own: the drill must say 'rig: VERDICT blackfog FAIL'.")
CFG_FLAG(owner_entity_beginplay_off, "owner_entity_beginplay_off", "dev", false, "VOTVCOOP_OWNER_ENTITY_BEGINPLAY_OFF",
    "Developer red arm of the black fog drill: never set; on the host. The owner lane counts the eye's begin play and owns no "
    "eye there, so an eye a Blueprint spawned (the black fog's) is announced to no peer: the drill must say 'rig: VERDICT blackfog FAIL' "
    "(the host's black fog made eyes and the client showed none of them).")
