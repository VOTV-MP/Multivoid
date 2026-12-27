// coop/config/config_registry_rows_dev_catalog.inc -- the model catalog's developer row (coop/model_catalog).

CFG_STRING(catalog_base, "catalog_base", "dev", "", "VOTVCOOP_CATALOG_BASE", false,
    "Test framework: an address that stands in for both hosts of the model catalog, taken only as "
    "http://127.0.0.1:<port> or http://[::1]:<port> and only in a rig's game.")
