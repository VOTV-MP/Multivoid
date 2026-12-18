// coop/config/config_registry_rows_dev_browser_resize.inc -- the [dev] row of the server browser's resize drill
// (coop/dev/browser_resize_drill.h). Included by config_registry_rows_dev_siblings.inc at its end, as _dev_host_window.inc is, so
// the row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(browser_resize_drill, "browser_resize_drill", "dev", "off", "off|green|red_released", "VOTVCOOP_BROWSER_RESIZE_DRILL",
    "Drill (solo, at the main menu, native browser on, drill_cursor on): opens the server browser and drags its corner grip with posted mouse "
    "messages by half the room the window has to grow on each axis, and judges that the window grew by twice the pointer's "
    "travel and that browser.width and browser.height hold the new size; closes and reopens the browser and judges the size "
    "that came back; drags the grip back past the least size and judges that the window stops at the rows' default. "
    "'red_released' (developer red arm, never set) lets the button go right after the press, so the pointer walks and the "
    "window must not follow, and the drill must say FAIL. 'rig: VERDICT browser-resize'. MUTATES browser.width and "
    "browser.height, put back at the end. A window with under 60 units to grow on both axes is INVALID, naming the sizes.")
