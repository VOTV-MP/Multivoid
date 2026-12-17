// coop/config/config_registry_rows_dev_pyramid.inc -- the [dev] rows of the walking pyramid's lane: its red arm for the
// brain's watches. Included by config_registry_rows_dev_siblings.inc after the world-kind row. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(pyramid_brain_gate_off, "pyramid_brain_gate_off", "dev", false, "VOTVCOOP_PYRAMID_BRAIN_GATE_OFF",
    "Developer red arm of the pyramid drill (client): never set. The pyramid's five brain bodies are not watched at the script "
    "gate on this peer, so its mirror's own brain runs and the drill must say FAIL at the first body that runs.")
