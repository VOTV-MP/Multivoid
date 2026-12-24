// coop/config/config_registry_rows_dev_death_fade.inc -- the [dev] row of the red of the fade after a revive
// (coop/player/death_revive). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(death_fade_red, "death_fade_red", "dev", false, "VOTVCOOP_DEATH_FADE_RED",
    "Developer red arm of the death drill's picture check: after a revive the fade from black is not started, so the "
    "first samples show the whole picture at once and the check must FAIL.")
