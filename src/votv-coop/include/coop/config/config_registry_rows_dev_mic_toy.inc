// coop/config/config_registry_rows_dev_mic_toy.inc -- the [dev] rows of the repeater toy's drill (coop/dev/mic_toy_drill)
// and of its two arms. Included by config_registry_rows_dev.inc. The entry forms are config_registry_rows.inc's.

CFG_FLAG(mic_toy_drill, "mic_toy_drill", "dev", false, "VOTVCOOP_MIC_TOY_DRILL",
    "Drill of the repeater toy's stream; set on BOTH peers, with a guest that leaves and rejoins (--rejoin, "
    "--rejoin-marker \"[MIC-TOY-DRILL] guest leaves for the rejoin\", --rejoin-when "
    "\"[MIC-TOY-DRILL] host: the guest left\"; not with mic_toy_own_record_off, which ends before the guest leaves). "
    "While set, no toy's stream starts on that machine (the toy's recorder is "
    "another component, which the drill never presses). Parts: refuse (the guest's own call of startStreaming, outside a "
    "press), press (its stream button), own-record (the record it captures of a toy set streaming), record (that toy "
    "taken and dropped, read on the host), join (the host's own streaming toy in the rejoined guest's world). One "
    "verdict, rig: VERDICT mic-toy. MUTATES the world: sets down two toys and holds the game's save switch off until the "
    "process ends.")
CFG_FLAG(mic_toy_rule_off, "mic_toy_rule_off", "dev", false, "VOTVCOOP_MIC_TOY_RULE_OFF",
    "Developer red arm of the repeater toy's drill (both peers): never set. The guest's rules and the host's claim are "
    "off; refuse, own-record, record and join must each FAIL, then the verdict is FAIL. In force only with "
    "mic_toy_drill set, whose guard still stops every toy's stream body.")
CFG_FLAG(mic_toy_own_record_off, "mic_toy_own_record_off", "dev", false, "VOTVCOOP_MIC_TOY_OWN_RECORD_OFF",
    "Developer arm of the repeater toy's drill (both peers): never set. The guest's two rules on the record (after "
    "loadData and after getData) are off; the refusal of a start outside a press and the host's claim stay on. The host "
    "receives a record that says true, and the drill ends after record: PASS when its own value is kept. Launch without "
    "--rejoin. In force only with mic_toy_drill set.")
