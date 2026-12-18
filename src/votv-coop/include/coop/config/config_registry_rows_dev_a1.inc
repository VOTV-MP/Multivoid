// coop/config/config_registry_rows_dev_a1.inc -- the [dev] rows of the a1 drill (coop/dev/a1_drill): its arms and its reds.
// Included by config_registry_rows_dev_siblings.inc after the roach drill's rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(a1_drill, "a1_drill", "dev", "off", "off|deep|fog|fogjoin|skin|skinjoin|travel", "VOTVCOOP_A1_DRILL",
    "Drill, four lanes' main effects; set on BOTH peers, and VOTVCOOP_CAN_DIR on both ('rig: VERDICT a1-<arm> "
    "PASS|FAIL|INVALID'). deep -- the host calls the game's own self-calling lib_C::end through the script gate and "
    "cancels the recursion past 256 watched bodies: the gate must have named the loop and broken it there (no watched body past that depth runs), and the game quits at its end by its "
    "own QuitGame (the run ends). fog -- the host starts a rolling fog after the client is in; the client's fog actor must "
    "hold the host's noise time within a few units after its own roll over the first host state. fogjoin -- the same with the fog started before "
    "the client joins, so the join's snapshot carries it. skin -- the host's skin announces reach the client while the "
    "host's chat.skin_changes is off at the join (hidden), switched on live (own setting off: hidden), then both on "
    "(shown); skinjoin adds a second client life, a rejoin, with the host's switch off at that join. travel -- each peer's own loadLevel to a sub-level is refused with the session standing and the player told "
    "why. It MUTATES the world (a fog is started) and the skin-lines settings; run it on a fresh host world.")
CFG_FLAG(a1_deep_red, "a1_deep_red", "dev", false, "VOTVCOOP_A1_DEEP_RED",
    "Developer red arm of the a1 drill (deep): never set; the host. The gate's nesting depth for naming a loop is raised past "
    "reach, so it says nothing and the drill must FAIL at the cancelled recursion.")
CFG_FLAG(weather_fog_time_off, "weather_fog_time_off", "dev", false, "VOTVCOOP_WEATHER_FOG_TIME_OFF",
    "Developer red arm of the a1 drill (fog, fogjoin): never set; the client. The host's fog noise time, pace and duration "
    "are not written onto the client's rolling-fog actor, so it keeps the noise it rolled for itself and the drill must FAIL "
    "at the mirror's own roll.")
CFG_FLAG(weather_fog_early_off, "weather_fog_early_off", "dev", false, "VOTVCOOP_WEATHER_FOG_EARLY_OFF",
    "Developer red arm of the a1 drill (fog only: in fogjoin no client is connected at the start): never set; the HOST. The host "
    "announces its rolling fog at the first detector pass after its "
    "actor stands, with no throttle, before the actor's begin play has rolled its noise time, so the first state carries a time that does not "
    "stay and the client's fog runs from the wrong one: the drill must FAIL at the client's own mirror roll.")
CFG_FLAG(skin_line_filter_off, "skin_line_filter_off", "dev", false, "VOTVCOOP_SKIN_LINE_FILTER_OFF",
    "Developer red arm of the a1 drill (skin): never set; the client. Neither the host's chat.skin_changes nor this player's "
    "own ui.chat.skin_changes holds a \"changed skin\" line back, so the drill must FAIL at the first line a setting should "
    "have hidden.")
CFG_FLAG(sub_level_refuse_off, "sub_level_refuse_off", "dev", false, "VOTVCOOP_SUB_LEVEL_REFUSE_OFF",
    "Developer red arm of the a1 drill (travel): never set; either peer. A session no longer refuses a trip to a sub-level, "
    "so the drill must FAIL at the first loadLevel the refusal did not cancel (the trip then runs, as it did).")
