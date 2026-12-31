// coop/config/config_registry_rows_dev_detector.inc -- the [dev] rows of the metal detector drill: the drill and its red
// arms. Included by config_registry_rows_dev_siblings.inc after the puppet gravity gun rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(detector_pulse_off, "detector_pulse_off", "dev", false, "VOTVCOOP_DETECTOR_PULSE_OFF",
    "Developer red arm of the metal detector drill: never set. This peer's own detector's checks are watched and counted "
    "and none is sent, as if the lane never saw them.")
CFG_FLAG(detector_bound_off, "detector_bound_off", "dev", false, "VOTVCOOP_DETECTOR_BOUND_OFF",
    "Developer red arm of the metal detector drill's forged arm: never set. The host plays and passes on a client's "
    "detector check without its budget and its reach test, as if the bound were not there.")
CFG_FLAG(detector_falloff_off, "detector_falloff_off", "dev", false, "VOTVCOOP_DETECTOR_FALLOFF_OFF",
    "Developer red arm of the metal detector drill's pulse arm: never set. On the peer that sets it another player's detector beeps "
    "with no falloff, heard across the map.")
CFG_ENUM(detector_drill, "detector_drill", "dev", "off", "off|pulse|forged", "VOTVCOOP_DETECTOR_DRILL",
    "Drill, the metal detector's lane; set on BOTH peers (one host, one client), nobody moved. The client switches its own "
    "player's detector on through the game's own verb, waits for twelve of its checks, switches it off and sends a marker "
    "behind them. pulse -- it also sends one found check at its own body, which the host must play (its pulse effect "
    "spawned) with every real check applied, its beeps through the near falloff. forged -- it sends one found check 50 m from its body instead, which the "
    "host must refuse, with every real check applied. The host says 'rig: VERDICT detector PASS|FAIL|INVALID' (the arm is "
    "in its reason); the client says its own lines. Red arms: detector_pulse_off on the client and detector_falloff_off on the host (pulse), "
    "detector_bound_off on the host (forged). With no buried item in front of the player every real check is empty: "
    "the found check is one the drill makes and sends through the lane's own encoder.")
