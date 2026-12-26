// coop/config/config_registry_rows_dev_gameover_drill.inc -- the [dev] row of the game-over drill
// (coop/dev/gameover_drill). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(gameover_drill, "gameover_drill", "dev", "off", "off|guest|alone", "VOTVCOOP_GAMEOVER_DRILL",
    "Drill: the revive after a Bad Sun's death leaves no game-over sequence. guest (BOTH peers): the client in slot "
    "1 is judged and the host brings the sun; alone: the host is judged with no peer connected. The judged player is "
    "put at the KPP gate, gets the sun at 08:00 with health written to 10, and after the revive's cleanup the "
    "sequence must have stood and be gone, ending on rig: VERDICT gameover. Its red is death_gameover_off=1, "
    "which must FAIL.")
