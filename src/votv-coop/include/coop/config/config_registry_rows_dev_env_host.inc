// coop/config/config_registry_rows_dev_env_host.inc -- the [dev] row of the env host's visibility. Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(env_host_listed, "env_host_listed", "dev", false, "VOTVCOOP_ENV_HOST_LISTED",
    "The env host (a peer started with net.role=host) creates its lobby LISTED instead of hidden, so the master's list shows "
    "the row once its own check has reached it. For a rig run whose client joins through the list; off, the env host is "
    "created hidden and no list ever holds it, not even for one beat.")
