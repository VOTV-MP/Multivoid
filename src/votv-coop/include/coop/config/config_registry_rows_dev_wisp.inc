// coop/config/config_registry_rows_dev_wisp.inc -- the [dev] rows of the coloured wisps' drill, included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_STRING(wisp_drill, "wisp_drill", "dev", "", "VOTVCOOP_WISP_DRILL", false,
    "Autonomous drill (BOTH peers, VOTVCOOP_CAN_DIR on both; MUTATES the world): the coloured wisps, a list of steps "
    "parted by commas or + and run in order (red, blu, b, p, g, o, w, bl; hostbl last; alone by itself, with no guest), read by "
    "coop/dev/wisp_drill.h. The host says `rig: VERDICT wisps PASS|FAIL|INVALID`; a w before another step needs the "
    "rig's --rejoin at the line `wisps: the guest is at the menu, ready to rejoin`.")
CFG_ENUM(wisp_red, "wisp_red", "dev", "off",
    "off|no_fade|no_order|no_spend|no_fire|no_beams",
    "VOTVCOOP_WISP_RED",
    "Developer red arm of wisp_drill: never set. no_fade: a guest's copy of a wisp is never landed, so it stays dark. "
    "no_order: the host does not send its touch word. no_spend: the host keeps the white or black wisp whose guest "
    "left. no_fire: the host does not deliver a parked creature's ignite on a guest. "
    "no_beams: a guest's copy of a killer wisp never has its beams' ends placed (wisp_beam_drill).")
