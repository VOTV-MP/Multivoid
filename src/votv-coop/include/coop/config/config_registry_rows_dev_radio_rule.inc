// coop/config/config_registry_rows_dev_radio_rule.inc -- the [dev] rows of the radio rule drill (coop/dev/radio_rule_drill): the drill
// and its reds. Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(radio_rule_drill, "radio_rule_drill", "dev", false, "VOTVCOOP_RADIO_RULE_DRILL",
    "Drill of the server rule voice.radio_reach_all (every peer; mp.py smoke --clients 2 on a fresh game, 'rig: VERDICT radio-rule "
    "PASS|FAIL|INVALID' from the host alone). The host's run carries voice.radio_reach_all=0 before the launch; every peer "
    "voice.enabled=1, voice.test_tone=1 and voice.mode=ptt. Each leg is one burst of 50 frames on the radio key, judged by mode at "
    "its stop marker or the first wrong frame: near (the host inside a 1500 cm range hears it from the speaker's body), far (the "
    "host walked beyond the range: at the volume floor), a client that marks against the rule (the host clears the marks), the host "
    "that marks against it (the clients hear a normal voice), and the rule turned on (a radio).")
CFG_ENUM(radio_rule_red, "radio_rule_red", "dev", "off", "off|keep|mark|seed", "VOTVCOOP_RADIO_RULE_RED",
    "Developer red arm of radio_rule_drill (never set). keep: the host's relay leaves a radio mark the rule refuses, so leg 3 must "
    "FAIL. mark: the speaker's capture marks whatever the rule says, so leg 1 must FAIL by the flags the host clears. seed: the host "
    "never writes its relay when the session starts, so leg 3 must FAIL.")
