// coop/config/config_registry_rows_dev_mod_settings_profile.inc -- the [dev] row of the mod-settings drill's profile arm red
// (coop/dev/mod_settings_drill.h). Included by config_registry_rows_dev_siblings.inc at its end, as _dev_skin_thumb_probe.inc is, so
// the row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(mod_settings_profile_red, "mod_settings_profile_red", "dev", false, "VOTVCOOP_MOD_SETTINGS_PROFILE_RED",
    "Developer red arm of mod_settings_drill=profile (never set otherwise): the Profile section's skin row takes the pick and "
    "asks the local body for nothing when Apply writes it, so the drill must FAIL with 'Apply asked the local body for no skin'.")
