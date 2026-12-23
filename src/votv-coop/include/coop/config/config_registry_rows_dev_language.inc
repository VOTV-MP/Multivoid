// coop/config/config_registry_rows_dev_language.inc -- the [dev] rows of the game's-language probe
// (coop/dev/language_probe.h) and drill (coop/dev/language_drill.h). Included by config_registry_rows_dev_siblings.inc at
// its end, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(ui_language_probe, "ui_language_probe", "dev", false, "VOTVCOOP_UI_LANGUAGE_PROBE",
    "Measure probe (any peer): two lines of what language the game runs in, at boot beside the mod's own language "
    "choice and at the first main menu. Each is 'language_probe: <where> language= locale= culture= windows= "
    "catalogue=': the engine's current language, locale and culture, the Windows display language, and the catalogue "
    "the mod built (none for English). Read-only.")
CFG_STRING(language_drill, "language_drill", "dev", "", "VOTVCOOP_LANGUAGE_DRILL", false,
    "Drill (one peer at the main menu, no session), ending on 'rig: VERDICT language-drill'. read: the game's language, "
    "locale and culture, the Windows display language, the mod's catalogue and the [Internationalization] section of "
    "GameUserSettings.ini, as they stand at the menu. pick:<tag> (needs drill_cursor=1): presses Settings, the "
    "screen's language button and the slot of <tag> with posted mouse messages, waits for the game's language to "
    "change, and reads all of it again. A pick is written to the player's own GameUserSettings.ini and the drill does "
    "not put it back: save the file before the run and restore it after.")
