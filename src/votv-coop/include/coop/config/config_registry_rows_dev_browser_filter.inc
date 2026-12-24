// coop/config/config_registry_rows_dev_browser_filter.inc -- the [dev] red rows of the server browser's driven self-check, one
// per arm (ui/server_browser_selftest_table.h, _pane.h, _include.h). Included by config_registry_rows_dev_siblings.inc at its
// end, as _dev_save_backups.inc is. The entry forms are config_registry_rows.inc's.

CFG_FLAG(browser_table_red, "browser_table_red", "dev", false, "VOTVCOOP_BROWSER_TABLE_RED",
    "The server browser self-check's red arm for TABLE SORT: the table is built with its Server and Players headers not "
    "catching their clicks, so the self-check's header click changes nothing and the verdict says FAIL.")

CFG_FLAG(browser_search_red, "browser_search_red", "dev", false, "VOTVCOOP_BROWSER_SEARCH_RED",
    "The server browser self-check's red arm for SEARCH: the search box is built without telling the list about a change, so "
    "the self-check's typed characters narrow nothing and the verdict says FAIL.")

CFG_FLAG(browser_pane_red, "browser_pane_red", "dev", false, "VOTVCOOP_BROWSER_PANE_RED",
    "The server browser self-check's red arm for MORE INFO: the pane's Players and More info headers are built without "
    "catching their clicks, so the self-check's click on More info folds nothing and the verdict says FAIL.")

CFG_FLAG(browser_include_red, "browser_include_red", "dev", false, "VOTVCOOP_BROWSER_INCLUDE_RED",
    "The server browser self-check's red arm for INCLUDE: the five include boxes are built without catching their clicks, so "
    "the self-check's click on a box changes nothing and the verdict says FAIL.")

CFG_FLAG(browser_dblclick_red, "browser_dblclick_red", "dev", false, "VOTVCOOP_BROWSER_DBLCLICK_RED",
    "The server browser self-check's red arm for DOUBLE CLICK JOIN: the list does not join on a double "
    "click, so a row still picks on a single click but the self-check's double click joins nothing, and the verdict says FAIL.")

CFG_FLAG(browser_scroll_red, "browser_scroll_red", "dev", false, "VOTVCOOP_BROWSER_SCROLL_RED",
    "The server browser self-check's red arm for ROWS FOLLOW: the list catches the box's scroll event and drops it, so the "
    "self-check's wheel moves the box and not the rows, and the verdict says FAIL.")
