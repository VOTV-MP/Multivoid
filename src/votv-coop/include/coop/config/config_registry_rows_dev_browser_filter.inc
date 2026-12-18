// coop/config/config_registry_rows_dev_browser_filter.inc -- the [dev] red row of the server browser's filter drill
// (coop/dev/browser_filter_drill.h; the drill's own enum row sits in config_registry_rows_dev.inc). Included by
// config_registry_rows_dev_siblings.inc at its end, as _dev_browser_resize.inc is. The entry forms are config_registry_rows.inc's.

CFG_FLAG(browser_filter_bind_off, "browser_filter_bind_off", "dev", false, "VOTVCOOP_BROWSER_FILTER_BIND_OFF",
    "The browser_filter_drill's red arm: the server browser's master tabs, its two filter boxes and its list rows are built "
    "without catching their clicks (their hover is still caught), so a posted click on a box, on the other tab or on a "
    "row changes nothing and the drill, run as 'green', 'tabs' or 'row', says FAIL once the click has been handled.")
