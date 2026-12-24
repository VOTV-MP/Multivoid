// coop/config/config_registry_rows_dev_mod_settings_profile.inc -- the [dev] row of the mod-settings drill's profile arm red
// (coop/dev/mod_settings_drill.h). Included by config_registry_rows_dev_siblings.inc at its end, as _dev_skin_thumb_probe.inc is, so
// the row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_INT(mod_settings_profile_red, "mod_settings_profile_red", "dev", 0, 0, 3, "VOTVCOOP_MOD_SETTINGS_PROFILE_RED",
    "Developer red arm of mod_settings_drill=profile (never set otherwise): 1 makes the Profile section's skin row take the pick and "
    "ask the local body for nothing when Apply writes it, so the drill must FAIL with 'Apply asked the local body for no skin'; 2 skips "
    "the bind of the Profile area's OnExpansionChanged, so the drill must FAIL with 'its OnExpansionChanged was not bound'; "
    "3 keeps the backup skin row from standing, so with a pak held (backup_skin_drill=stage) the drill must FAIL at its first "
    "check of that row.")
