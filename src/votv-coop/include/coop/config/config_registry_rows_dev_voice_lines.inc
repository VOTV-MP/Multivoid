// coop/config/config_registry_rows_dev_voice_lines.inc -- the [dev] row of the voice lines drill (coop/dev/voice_lines_drill): one
// row for the drill and its red. Included by config_registry_rows_dev_siblings.inc, so it keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(voice_lines_drill, "voice_lines_drill", "dev", "off", "off|on|red", "VOTVCOOP_VOICE_LINES_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT voice_lines PASS|FAIL|INVALID'; the run sets voice.enabled=1, voice.test_tone=1 and "
    "voice.mode=ptt on both): the voice lines in the lower left corner come and go with what the peers say, mute and hear on the "
    "radio, stand in their place, go under the pause menu and say when there is no microphone. red: a line a voice raised stays "
    "after the voice stops, so the first talk step must FAIL.")
