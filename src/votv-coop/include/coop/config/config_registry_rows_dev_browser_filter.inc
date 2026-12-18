// coop/config/config_registry_rows_dev_browser_filter.inc -- the [dev] red rows of the server browser: its filter drill's
// (coop/dev/browser_filter_drill.h; the drill's own enum row sits in config_registry_rows_dev.inc) and its table self-check's
// and pane self-checks (ui/server_browser_selftest_table.h, _pane.h). Included by
// config_registry_rows_dev_siblings.inc at its end, as _dev_host_window.inc is. The entry forms are config_registry_rows.inc's.

CFG_FLAG(browser_filter_bind_off, "browser_filter_bind_off", "dev", false, "VOTVCOOP_BROWSER_FILTER_BIND_OFF",
    "The browser_filter_drill's red arm: the server browser's master tabs, its two filter boxes and its list rows are built "
    "without catching their clicks (their hover is still caught), so a posted click on a box, on the other tab or on a "
    "row changes nothing and the drill, run as 'green', 'tabs' or 'row', says FAIL once the click has been handled.")

CFG_FLAG(browser_table_red, "browser_table_red", "dev", false, "VOTVCOOP_BROWSER_TABLE_RED",
    "The server browser self-check's red arm for TABLE SORT and SEARCH: the table is built with its Server and Players "
    "headers not catching their clicks and its search box not telling the list about a change, so the self-check's header "
    "click and typed characters change nothing and both verdicts say FAIL.")

CFG_FLAG(browser_pane_red, "browser_pane_red", "dev", false, "VOTVCOOP_BROWSER_PANE_RED",
    "The server browser self-check's red arm for MORE INFO: the pane's Players and More info headers are built without "
    "catching their clicks, so the self-check's click on More info folds nothing and the verdict says FAIL.")
