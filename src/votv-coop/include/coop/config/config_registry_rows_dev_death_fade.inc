// coop/config/config_registry_rows_dev_death_fade.inc -- the [dev] rows of the reds of what the screen shows after a
// revive (coop/player/death_revive, coop/player/death_screen). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(death_fade_red, "death_fade_red", "dev", false, "VOTVCOOP_DEATH_FADE_RED",
    "Developer red arm of the death drill's picture check: after a revive the fade from black is not started, so the "
    "picture does not come up by degrees and the check must FAIL.")
CFG_FLAG(death_gameover_off, "death_gameover_off", "dev", false, "VOTVCOOP_DEATH_GAMEOVER_OFF",
    "Developer red arm of the death drill's game-over check: a revive leaves the game-over sequence and its screen "
    "standing, so the check must FAIL.")
