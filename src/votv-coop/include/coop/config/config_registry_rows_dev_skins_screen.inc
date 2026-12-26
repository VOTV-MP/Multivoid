// coop/config/config_registry_rows_dev_skins_screen.inc -- the [dev] row of the drill of the Skins screen
// (coop/dev/skins_screen_drill.h) and of its red arms (coop/dev/skins_screen_red.h), included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(skins_screen_drill, "skins_screen_drill", "dev", "off", "off|on|pause|pictures|no_news|no_front|eager_mark|entry_last",
    "VOTVCOOP_SKINS_SCREEN_DRILL",
    "Drill of the Skins screen by posted clicks (drill_cursor on). on: at the main menu, the menu line, the tiles, a pick, "
    "a pick the body refuses, Wear, Rename, a rename made elsewhere, a file copied in, Delete of the worn skin and of a "
    "refused file, Escape. pause: in a hosted world, the line, Wear, Back, and the resume that closes the screen. "
    "pictures: the screens in English, Russian and Chinese for the rig to capture. The others are on's reds, honoured "
    "only in a process the test rig started. no_news: the screen does not hear the skin library. no_front: it does not "
    "hear the window come to the front. eager_mark: the worn mark moves at the press. entry_last: the menu line is put at "
    "the end. Verdict 'rig: VERDICT skins-screen PASS|FAIL|INVALID'.")
