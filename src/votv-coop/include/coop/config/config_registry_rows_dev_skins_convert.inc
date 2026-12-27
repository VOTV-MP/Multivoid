// coop/config/config_registry_rows_dev_skins_convert.inc -- the [dev] row of the drill of the Skins screen's tab "Convert
// a model" (coop/dev/skins_convert_drill.h) and of its red arms (coop/dev/skins_convert_red.h), included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(skins_convert_drill, "skins_convert_drill", "dev", "off",
    "off|on|pictures|window|t_listed|lost_rows|stale_apply|silent_refusal", "VOTVCOOP_SKINS_CONVERT_DRILL",
    "Drill of the tab 'Convert a model' of the Skins screen by posted clicks (drill_cursor on), at the main menu. on: the "
    "'+' tile, three files chosen (a model, its textures' file, a broken one), a name and the mark, Convert, Wear, Back, "
    "and from Settings the row that opens the tab, where Apply must write no old pick. pictures: the tab in English, "
    "Russian and Chinese for the rig to capture. window: Windows' own file window opened and closed, then a click on the "
    "screen. The others are on's reds, honoured only in a process the test rig started. t_listed: the textures' file gets "
    "a row. lost_rows: leaving the screen empties the list. stale_apply: an older staged pick of Settings stays. "
    "silent_refusal: a model that was not made says no reason. Verdict 'rig: VERDICT skins-convert PASS|FAIL|INVALID'.")
