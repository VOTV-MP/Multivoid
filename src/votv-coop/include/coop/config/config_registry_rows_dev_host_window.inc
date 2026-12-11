// coop/config/config_registry_rows_dev_host_window.inc -- the [dev] row of the hosting window's drill
// (coop/dev/host_window_drill.h). Included by config_registry_rows_dev_siblings.inc at its end, as
// _dev_save_backups.inc is, so the row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(host_window_drill, "host_window_drill", "dev", "off", "off|green|red_row_shift|red_preview",
    "VOTVCOOP_HOST_WINDOW_DRILL",
    "Drill (solo, at the main menu, native browser on, browser_autoopen and host_window_autoopen off, at least one "
    "save on disk that stores a screenshot, else INVALID): opens the native browser and then the hosting window as the "
    "browser's Host button does, scrolls the first such save's row into view and clicks it with posted mouse messages, "
    "and judges that the click chose that save, that the window's preview image holds a texture of the size the "
    "screenshot's header names, and that a click on a backup row of it makes that backup what Next hosts; then presses "
    "Next to open step two (nothing is hosted), Back out of it and Back out of the window. It captures the game window "
    "at the browser, the hosting window with the save chosen and step two, as coop-screenshots/host_window_<screen>.png. "
    "'red_row_shift' (developer red arm, never set) aims the click one row above the picked row, and the drill must say "
    "FAIL; 'red_preview' (the same) makes the window drop the screenshot's bytes instead of importing them, so the "
    "preview image holds no texture, and the drill must say FAIL. 'rig: VERDICT host-window'.")
