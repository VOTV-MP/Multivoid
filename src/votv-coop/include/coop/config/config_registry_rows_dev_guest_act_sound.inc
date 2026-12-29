// coop/config/config_registry_rows_dev_guest_act_sound.inc -- the [dev] rows of the drill of a guest's acts heard on the host
// (coop/dev/guest_act_sound_drill.h). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(guest_act_sound_drill, "guest_act_sound_drill", "dev", "off", "off|on", "VOTVCOOP_GUEST_ACT_SOUND_DRILL",
    "Drill (the host and client 1; `rig: VERDICT guest-act-sound`): the client presses the cargo lift, pulls the cremator's "
    "lever and takes an ATV's wheel off, each run by the host, and the host's game plays each one's sounds at the device and "
    "none in the host's ear. It MUTATES the world.")
CFG_ENUM(guest_act_sound_red, "guest_act_sound_red", "dev", "off", "off|lift|lever|bolt", "VOTVCOOP_GUEST_ACT_SOUND_RED",
    "Developer red arm of that drill (the host; FAIL at the step it names): that act's sounds are left as the game plays them.")
