// coop/config/config_registry_rows_dev_furfur.inc -- the [dev] rows of the Furfur lanes' drill (coop/dev/furfur_drill)
// and its red arms (coop/dev/furfur_red). Included by config_registry_rows_dev_siblings.inc after the browser resize
// rows, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(furfur_drill, "furfur_drill", "dev", "off", "off|seen|own|last|alone|skull|every|toilet",
    "VOTVCOOP_FURFUR_DRILL",
    "Drill (EVERY peer, the same value): the Furfur haunts one player and stands on every screen. The host says the "
    "arm's verdict, 'rig: VERDICT furfur-<arm> PASS|FAIL|INVALID', by an event; a bound says only INVALID. seen (two "
    "players): guest 1's Furfur keeps while the host looks and turns away, goes with its dream for guest 1 alone when "
    "its timer runs out in sight, and goes unseen when guest 1 turns away. own (two): the host's dreamer is not sent "
    "to the guest. last (two): the haunted guest leaves a showing distance alone would keep, letting go ends it, and "
    "the host alone has the single-player Furfur. alone (one): a host without guests serves and hooks nothing. "
    "skull (two): a wend skull's ten haunt the guest who dropped it. every (three): guest 2 sees the copy and its "
    "eyes follow guest 1, guest 2 "
    "rejoins, guest 1 dies and leaves. toilet (three): the 03:33 toilet's Furfur stands on every screen, and an ask "
    "at 4:00 is refused. Red arms: furfur_red.")
CFG_ENUM(furfur_red, "furfur_red", "dev", "off",
    "off|gaze_off|dream_all|dream_row_off|haunt_off|state_one|look_off|toilet_own|toilet_hour_off|burner_off|letgo_off",
    "VOTVCOOP_FURFUR_RED",
    "Developer red arms of the Furfur drill: never set in play. Each breaks one half of the lane and its arm must say "
    "FAIL: gaze_off and dream_all (seen), dream_row_off (own), haunt_off, state_one and look_off (every), toilet_own "
    "and toilet_hour_off (toilet), burner_off (skull), letgo_off (last).")
