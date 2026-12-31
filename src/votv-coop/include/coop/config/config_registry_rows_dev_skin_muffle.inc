// coop/config/config_registry_rows_dev_skin_muffle.inc -- the [dev] rows of the drill of a skin's body and the sounds behind
// it (coop/dev/skin_muffle_drill), included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(skin_muffle_drill, "skin_muffle_drill", "dev", false, "VOTVCOOP_SKIN_MUFFLE_DRILL",
    "Drill (the host and slot 1): the host drives an ATV in a kerfur skin and looks five ways; no player's body may block the "
    "sound occlusion channel. The host says 'rig: VERDICT skin-muffle PASS|FAIL|INVALID'.")
CFG_FLAG(skin_muffle_red, "skin_muffle_red", "dev", false, "VOTVCOOP_SKIN_MUFFLE_RED",
    "Developer red: a player's body goes on blocking the sound occlusion channel, so a skin's shape muffles its wearer's "
    "sounds (skin_muffle_drill, which must FAIL).")
