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
CFG_FLAG(sound_tools_off, "sound_tools_off", "dev", false, "VOTVCOOP_SOUND_TOOLS_OFF",
    "Developer red arm of the sound drill, set on every peer: never set. The sounds of the held tools are left out of the "
    "sound table, so a tool's use is heard by the player holding it alone.")
CFG_FLAG(sound_body_off, "sound_body_off", "dev", false, "VOTVCOOP_SOUND_BODY_OFF",
    "Developer red arm of the sound drill, set on every peer: never set. The sounds of a player's body are left out of the "
    "sound table, so a hurt or drowning player is heard by nobody else.")
CFG_FLAG(sound_devices_off, "sound_devices_off", "dev", false, "VOTVCOOP_SOUND_DEVICES_OFF",
    "Developer red arm of the sound drill, set on every peer: never set. The sounds of a mined vein, a mined crystal and a "
    "safe's dial are left out of the sound table, so they are heard by the player at them alone.")
CFG_ENUM(sound_drill, "sound_drill", "dev", "off", "off|hit|knock|far|hostworld|index|grime|tool|body|device", "VOTVCOOP_SOUND_DRILL",
    "Drill, the sound relay; set on ALL THREE peers (one host, two clients, so the rig's --clients 2) with "
    "VOTVCOOP_CAN_DIR on all. hit -- client 1 takes a crowbar and swings at the floor: the host and client 2 must play its "
    "sound. knock -- the host fires the vent knocker and runs its knock: both clients must play it. grime -- the host takes a sponge and scrubs a grime decal: both clients must play its squelch. tool -- client 1 loads every held item's sound of the table and finds each at its own place, then saws the floor with a hacksaw: the host and client 2 must play the saw. body -- client 1 loads every body sound of the table, then drowns for one breath: the host and client 2 must play it. device -- client 1 loads every device sound of the table, then strikes a crystal with a pickaxe: the host and client 2 must play it. far, hostworld, index "
    "-- client 1 sends the host a sound that is out of reach of its body, a church bell, a sound past the table: the host "
    "must refuse it for that reason and no peer may play it. The host says 'rig: VERDICT sound-<arm> PASS'; any peer may "
    "say FAIL or INVALID. Red arms: sound_send_off (hit, knock, grime, tool, body, device), sound_tools_off (tool), sound_body_off (body), sound_devices_off (device), sound_judge_off (far, hostworld), sound_index_check_off "
    "(index).")
