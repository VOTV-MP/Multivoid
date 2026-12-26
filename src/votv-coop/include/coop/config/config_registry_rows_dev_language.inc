// coop/config/config_registry_rows_dev_language.inc -- the [dev] rows of the game's-language probe
// (coop/dev/language_probe.h), drill (coop/dev/language_drill.h) and the red of the language choice. Included by
// config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_FLAG(ui_language_probe, "ui_language_probe", "dev", false, "VOTVCOOP_UI_LANGUAGE_PROBE",
    "Measure probe (any peer): two lines of what language the game runs in, at boot beside the mod's own language "
    "choice and at the first main menu. Each is 'language_probe: <where> language= locale= culture= windows= "
    "catalogue=': the engine's current language, locale and culture, the Windows display language, and the catalogue "
    "the mod built (none for English). Read-only.")
CFG_STRING(language_drill, "language_drill", "dev", "", "VOTVCOOP_LANGUAGE_DRILL", false,
    "Drill, ending on 'rig: VERDICT language-drill'. The value is read, read:<catalogue>, pick:<tag>, a read and a "
    "pick joined by '+', live or live:pause. All but live:pause run on one peer at the main menu with no session. read: the "
    "game's language, locale and culture, the Windows display language, the mod's catalogue and the "
    "[Internationalization] section of GameUserSettings.ini, as they stand at the menu; with a catalogue named ('none' "
    "for English) the mod's must be that one. pick (needs drill_cursor=1): presses Settings, the screen's language "
    "button and the slot of <tag> with posted mouse messages, waits for the game's language to change, and reads all of "
    "it again. live (starting in English, needs drill_cursor=1): picks ru, en, zh and ru, reading the Join button, the version line, the server "
    "browser and Settings off their widgets after each, with a drop-down moved and not applied through the last. live:pause "
    "(a hosted world) picks ru in the pause menu and reads the Players button and page. A pick is written "
    "to the settings file the GameUserSettingsINI= switch names, else to the player's own GameUserSettings.ini, and the "
    "drill does not put it back: save the file before the run and restore it after.")
CFG_FLAG(l10n_bare_zh_red, "l10n_bare_zh_red", "dev", false, "VOTVCOOP_L10N_BARE_ZH_RED",
    "The red arm of the language choice: a bare zh is not made zh_CN, so the game's Chinese reaches no catalogue and the "
    "language drill fails on it. Changes nothing else.")
CFG_FLAG(l10n_live_red, "l10n_live_red", "dev", false, "VOTVCOOP_L10N_LIVE_RED",
    "The red arm of the live language change: the surfaces are not told of a choice, so the language drill's live arms fail "
    "on the first word it reads. Changes nothing else.")
