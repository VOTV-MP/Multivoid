// coop/config/config_registry_rows_dev_detector.inc -- the [dev] rows of the metal detector drill: the drill and its three red
// arms. Included by config_registry_rows_dev_siblings.inc after the puppet gravity gun rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(detector_pulse_off, "detector_pulse_off", "dev", false, "VOTVCOOP_DETECTOR_PULSE_OFF",
    "Developer red arm of the metal detector drill's pulse arm, on the HOST: never set. The host runs a client's asked "
    "checks and sends none of its answers, nor its own detector's checks, as if the lane never saw them.")
CFG_FLAG(detector_bound_off, "detector_bound_off", "dev", false, "VOTVCOOP_DETECTOR_BOUND_OFF",
    "Developer red arm of the metal detector drill's forged arm, on the HOST: never set. The host answers a client's ask "
    "with no judge, and plays and passes on a client's own check, as if the judge were not there.")
CFG_FLAG(detector_ask_off, "detector_ask_off", "dev", false, "VOTVCOOP_DETECTOR_ASK_OFF",
    "Developer red arm of the metal detector drill's pulse arm, on the CLIENT: never set. The client's own detector runs "
    "its own check on its own copies of the buried items and asks the host nothing, as before the check was the host's.")
CFG_ENUM(detector_drill, "detector_drill", "dev", "off", "off|pulse|forged", "VOTVCOOP_DETECTOR_DRILL",
    "Drill, the metal detector's lane; set on BOTH peers (one host, one client), nobody walked. The host spawns a buried "
    "item 6 m ahead of its body of the client and says go; the client turns its view to the floor 2 m ahead, switches its "
    "worn detector on through the game's own verb and waits for twelve asks. pulse -- every ask must be answered by the "
    "host's own check and written into the client's detector, at least one of them found, and no check's body may run on "
    "the client. forged -- the client also sends an ask aimed 50 m from its body and a found check of its own, which the "
    "host must refuse and answer empty. The host says 'rig: VERDICT detector PASS|FAIL|INVALID' (the arm is in its "
    "reason). Red arms: detector_ask_off on the client and detector_pulse_off on the host (pulse), detector_bound_off on "
    "the host (forged).")
