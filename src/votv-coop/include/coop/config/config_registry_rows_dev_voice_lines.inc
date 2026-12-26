// coop/config/config_registry_rows_dev_voice_lines.inc -- the [dev] row of the voice lines drill (coop/dev/voice_lines_drill): one
// row for the drill and its red. Included by config_registry_rows_dev_siblings.inc, so it keeps its place in every expansion of
// the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(voice_lines_drill, "voice_lines_drill", "dev", "off", "off|on|red", "VOTVCOOP_VOICE_LINES_DRILL",
    "Drill (BOTH peers, 'rig: VERDICT voice_lines PASS|FAIL|INVALID'; the run sets voice.enabled=1, voice.test_tone=1 and "
    "voice.mode=ptt on both): the voice lines in the lower left corner come and go with what the peers say, mute and hear on the "
    "radio, stand in their place, go under the pause menu and say when there is no microphone. red: a line a voice raised stays "
    "after the voice stops, so the first talk step must FAIL.")
CFG_FLAG(walkie_drill, "walkie_drill", "dev", false, "VOTVCOOP_WALKIE_DRILL",
    "Drill (a host alone, in a world): a walkie-talkie is put in the hand, switched off and on by the hand's right button, "
    "and the radio tower is broken and repaired; after each step the item's mesh and what the radio answers are judged "
    "(coop/dev/walkie_drill).")
CFG_ENUM(walkie_pair_drill, "walkie_pair_drill", "dev", "off", "off|on|red|red_range", "VOTVCOOP_WALKIE_PAIR_DRILL",
    "Drill (BOTH peers, coop/dev/walkie_pair_drill.h; voice.test_tone=1 and voice.mode=ptt): the host speaks through a walkie-talkie "
    "with no key held, and the client judges how it hears that from afar with no walkie-talkie, with one, with it off and on again, "
    "then halfway to the map's fence, past it, and beside the host; `rig: VERDICT walkie-pair PASS|FAIL|INVALID` from the client. "
    "red: the client hears every radio whatever it carries, so the first leg must FAIL. red_range: distance costs nothing, so the halfway leg must FAIL.")
