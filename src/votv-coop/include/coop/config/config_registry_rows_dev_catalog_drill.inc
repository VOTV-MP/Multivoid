// coop/config/config_registry_rows_dev_catalog_drill.inc -- the [dev] row of the drill of the model catalog
// (coop/dev/catalog_drill.h) and of its red arms (coop/dev/catalog_red.h), included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(catalog_drill, "catalog_drill", "dev", "off", "off|page|hostile|pictures|site|no_adult|split_set|lost_job",
    "VOTVCOOP_CATALOG_DRILL",
    "Drill of the Skins screen's tab Model catalog by posted clicks (drill_cursor on), at the main menu, against a server "
    "on the loopback (catalog_base). page: the list, search, the 18+ switch, pictures, downloads, cancel, and a download "
    "that goes on after the tab is left. hostile: bad and oversized pictures, and a failing, oversized, redirected or "
    "refused list over one already taken, which stays. pictures: the tab in English, Russian and Chinese. site: with no "
    "catalog_base, one look at the real site and one model of it, run by hand before a release. no_adult and "
    "lost_job are page and split_set is hostile, each broken on purpose and honoured only in a process the test rig "
    "started. Verdict 'rig: VERDICT catalog PASS|FAIL|INVALID'.")
