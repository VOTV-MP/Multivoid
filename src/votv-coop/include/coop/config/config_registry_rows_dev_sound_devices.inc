// coop/config/config_registry_rows_dev_sound_devices.inc -- the [dev] row of the sound device drill
// (coop/dev/sound_device_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(sound_device_drill, "sound_device_drill", "dev", "off", "off|freed|red", "VOTVCOOP_SOUND_DEVICE_DRILL",
    "Drill of the sound device ids kept for the game (a host alone will do): each id the system hands the game lies in a "
    "page that is given back when the listing returns. freed: the game must still get its list of microphones, 'rig: "
    "VERDICT sound-devices PASS'. red: our copy is not handed out, and the game must crash as the world loads. It needs "
    "a machine with a microphone besides the default entry.")
