// coop/config/config_registry_rows_dev_browser_filter.inc -- the [dev] red rows of the server browser's driven self-check, one
// per arm (ui/server_browser_selftest_table.h, _pane.h, _include.h). Included by config_registry_rows_dev_siblings.inc at its
// end, as _dev_host_window.inc is. The entry forms are config_registry_rows.inc's.

CFG_FLAG(browser_table_red, "browser_table_red", "dev", false, "VOTVCOOP_BROWSER_TABLE_RED",
    "The server browser self-check's red arm for TABLE SORT and SEARCH: the table is built with its Server and Players "
    "headers not catching their clicks and its search box not telling the list about a change, so the self-check's header "
    "click and typed characters change nothing and both verdicts say FAIL.")

CFG_FLAG(browser_pane_red, "browser_pane_red", "dev", false, "VOTVCOOP_BROWSER_PANE_RED",
    "The server browser self-check's red arm for MORE INFO: the pane's Players and More info headers are built without "
    "catching their clicks, so the self-check's click on More info folds nothing and the verdict says FAIL.")

CFG_FLAG(browser_include_red, "browser_include_red", "dev", false, "VOTVCOOP_BROWSER_INCLUDE_RED",
    "The server browser self-check's red arm for INCLUDE: the four include boxes are built without catching their clicks, so "
    "the self-check's click on a box changes nothing and the verdict says FAIL.")

CFG_FLAG(browser_dblclick_red, "browser_dblclick_red", "dev", false, "VOTVCOOP_BROWSER_DBLCLICK_RED",
    "The server browser self-check's red arm for DOUBLE CLICK JOIN: the list's rows are built without catching their clicks, "
    "so the self-check's double click picks nothing and joins nothing, and the verdict says FAIL.")
