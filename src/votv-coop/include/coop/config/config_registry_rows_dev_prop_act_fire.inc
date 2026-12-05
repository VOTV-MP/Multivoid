// coop/config/config_registry_rows_dev_prop_act_fire.inc -- the [dev] rows of the fire drill (fire is the host's, on
// coop/props/prop_act_fire): its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(fire_client_runs_on, "fire_client_runs_on", "dev", false, "VOTVCOOP_FIRE_CLIENT_RUNS_ON",
    "Developer red arm of the fire drill's fire arm (the CLIENT): never set. A client's copy of a burning prop runs its own fire "
    "(the flammable's tick, spread, ignite and extinguish are not cancelled), so the drill must say FAIL at the first copy tick or "
    "spread that runs.")
