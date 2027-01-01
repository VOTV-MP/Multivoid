// coop/config/config_registry_rows_dev_sound_relay.inc -- the [dev] rows of the sound relay's drill: its red arms. Included
// by config_registry_rows_dev.inc after the world-sound rows, so each row keeps its place in every expansion of the list.
// The entry forms are config_registry_rows.inc's.

CFG_FLAG(sound_send_off, "sound_send_off", "dev", false, "VOTVCOOP_SOUND_SEND_OFF",
    "Developer red arm of the sound drill: never set. The relay's hook plays a catalogued sound here as the game does and "
    "sends nothing for it, so no other peer hears it.")
CFG_FLAG(sound_judge_off, "sound_judge_off", "dev", false, "VOTVCOOP_SOUND_JUDGE_OFF",
    "Developer red arm of the sound drill: never set. The host does not judge a client's sound (its caller, its budget, "
    "its place): it plays what it is asked and sends it on.")
CFG_FLAG(sound_index_check_off, "sound_index_check_off", "dev", false, "VOTVCOOP_SOUND_INDEX_CHECK_OFF",
    "Developer red arm of the sound drill: never set. A peer that receives a sound whose index is past its table takes "
    "the index modulo the table's size and plays that sound, instead of refusing it.")
CFG_STRING(sound_table_red, "sound_table_red", "dev", "off", "VOTVCOOP_SOUND_TABLE_RED", false,
    "Developer red arm of the sound drill: never set. off, or a comma list of tools, body, devices, near, spelling and "
    "digest, each a change to this peer's sound table. tools, body and devices take that caller off every sound of a "
    "player's, and a sound left with none is not in the table. near: no sound takes the near falloff. spelling: the impact "
    "sounds' paths are spelt in capitals, as another machine may hold them, and the table stays the same. digest: their "
    "keys are too, so this peer's table is another one and its sounds are refused.")
CFG_WORDS(sound_table_red, "off", "tools|body|devices|near|spelling|digest")
CFG_STRING(sound_drill, "sound_drill", "dev", "off", "VOTVCOOP_SOUND_DRILL", false,
    "Drill, the sound relay; set on every peer, with VOTVCOOP_CAN_DIR on all: one host and two clients (the rig's "
    "--clients 2), or one client for a run of near alone or of reds. off, or a comma list of parts, run in the order "
    "written. hit -- client 1 takes a crowbar and swings at the floor: the host and client 2 must play its sound. knock -- "
    "the host fires the vent knocker and runs its knock: both clients must play it. grime -- the host takes a sponge and "
    "scrubs a grime decal: both clients must play its squelch. tool -- client 1 loads every held item's sound of the table "
    "and finds each at its own place, then saws the floor with a hacksaw: the host and client 2 must play the saw. body -- "
    "client 1 does the same for the body's sounds, then drowns for one breath. device -- client 1 does the same for the "
    "devices' sounds, then strikes a crystal with a pickaxe. "
    "repair -- client 1 mends an ATV: the host and client 2 must play it. grill -- client 1 lights a grill, which the host "
    "runs for it: the host and client 2 must play it at the grill. near -- client 1 finds the small sounds marked near, then "
    "sends a tick at its own place: the host must play it with the near falloff. far, hostworld, index -- client 1 sends "
    "the host a sound that is out of reach of its body, a church bell, a sound past the table: the host must refuse it for "
    "that reason and no peer may play it. The host says 'rig: VERDICT sound PASS', FAIL or INVALID, and each part ends on "
    "a [SOUND-DRILL] line. Red arms: sound_send_off (hit, knock, grime, tool, body, device), sound_table_red=tools (tool), "
    "=body (body), =devices (device, repair, grill), =near on the host or =digest on client 1 (near), sound_judge_off (far, hostworld), "
    "sound_index_check_off (index).")
CFG_WORDS(sound_drill, "off", "hit|knock|far|hostworld|index|grime|tool|near|body|device|repair|grill")
