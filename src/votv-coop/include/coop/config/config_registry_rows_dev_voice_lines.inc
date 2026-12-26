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
CFG_ENUM(walkie_battery_drill, "walkie_battery_drill", "dev", "off", "off|on|red|red_spend|pair|pair_red", "VOTVCOOP_WALKIE_BATTERY_DRILL",
    "Drill (a host alone, in a world; `rig: VERDICT walkie-battery PASS|FAIL|INVALID`): a walkie-talkie of an older save gets a full "
    "battery; its battery goes out into the inventory and an accumulator in by the hand's left button, none lost and none doubled, "
    "also with no room; the charge runs by the game's clock down to nothing, and it switches itself off (coop/dev/walkie_battery_drill). "
    "red: a battery put in stays in the inventory too, so that step must FAIL. red_spend: the charge never runs, so its step must FAIL. "
    "pair (BOTH peers): the client puts an accumulator of 37 percent in, switches the walkie-talkie on and throws it down, and the host "
    "reads the charge in the client's hand and in the one on the ground. pair_red: the client's hand always has 100, so the host must FAIL.")
CFG_ENUM(walkie_away_drill, "walkie_away_drill", "dev", "off", "off|on|red|pair|pair_red|red_profile", "VOTVCOOP_WALKIE_AWAY_DRILL",
    "Drill (`rig: VERDICT walkie-away PASS|FAIL|INVALID`, coop/dev/walkie_away_drill). on (a host alone): walkie-talkies stay out of a "
    "nightmare and come back as they were. red: they are not taken out, so the dream's step must FAIL. pair (BOTH peers; voice.test_tone=1 "
    "and voice.mode=activation): the client goes to another map, dies there, and has a nightmare; both judge what the radio carries. pair_red: "
    "another map costs nothing, so its steps must FAIL. red_profile (BOTH peers): the client's profile leaves out what stayed behind, so "
    "the host must FAIL (`walkie-away-host`).")
CFG_ENUM(radio_haunt_drill, "radio_haunt_drill", "dev", "off", "off|pair|pair_red", "VOTVCOOP_RADIO_HAUNT_DRILL",
    "Drill (BOTH peers; voice.test_tone=1, voice.mode=activation; `rig: VERDICT radio-haunt PASS|FAIL|INVALID`, coop/dev/radio_haunt_drill): both "
    "talk on the radio, the host sends each of the four hauntings, and the client judges what plays, that its own phrase does not, that "
    "voice.no_echo drops what was kept, and that the host reads its radio. pair_red: the client never tells its radio, so the host "
    "sends it nothing and it must FAIL.")
CFG_ENUM(far_double_drill, "far_double_drill", "dev", "off", "off|pair|pair_red", "VOTVCOOP_FAR_DOUBLE_DRILL",
    "Drill (BOTH peers; `rig: VERDICT far-double PASS|FAIL|INVALID`, coop/dev/far_double_drill): the host orders its double twice, and "
    "the client judges where it stands, that it was not put in the picture, that it stays while it is looked at, goes when it is looked "
    "away from, and goes from a look held on it. pair_red: it is put in the picture and never goes, so it must FAIL.")
CFG_ENUM(signal_module_drill, "signal_module_drill", "dev", "off", "off|on|red|pair|pair_red|join", "VOTVCOOP_SIGNAL_MODULE_DRILL",
    "Drill (`rig: VERDICT signal-module PASS|FAIL`, coop/dev/signal_module_drill). on (a host alone): a signal module hung on a tower's "
    "platform works, and does not with the tower broken, under the platform or taken off. red: a broken tower does not stop it, so that step "
    "must FAIL. pair and join (BOTH peers): the host hangs one once the client is in, or before, and the client judges what it reads. "
    "pair_red: the host never hangs it, so the client must FAIL.")
CFG_ENUM(walkie_pair_drill, "walkie_pair_drill", "dev", "off", "off|on|red|red_range", "VOTVCOOP_WALKIE_PAIR_DRILL",
    "Drill (BOTH peers, coop/dev/walkie_pair_drill.h; voice.test_tone=1 and voice.mode=ptt): the host speaks through a walkie-talkie "
    "and sends nothing until it holds the talk key, then the client judges how it hears that from afar with no walkie-talkie, with one, with it off and on again, "
    "then halfway to the map's fence, past it, and beside the host; `rig: VERDICT walkie-pair PASS|FAIL|INVALID` from the client. "
    "red: the client hears every radio whatever it carries, so the first leg must FAIL. red_range: distance costs nothing, so the halfway leg must FAIL.")
