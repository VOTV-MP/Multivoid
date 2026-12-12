// coop/config/config_registry_rows_dev_prop_health.inc -- the [dev] rows of the prop health drill (a prop's health crosses, on
// coop/props/prop_act_health): its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(prop_health_off, "prop_health_off", "dev", false, "VOTVCOOP_PROP_HEALTH_OFF",
    "Developer red arm of the prop health drill (the HOST, or the CLIENT that authors the prop): never set. The health drain reads "
    "the marked props and sends nothing, so the other peers' copies keep the figure they had and the drill must say FAIL at its "
    "judge word (the copy reads a stale health).")
CFG_FLAG(prop_health_init_order_off, "prop_health_init_order_off", "dev", false, "VOTVCOOP_PROP_HEALTH_INIT_ORDER_OFF",
    "Developer red arm of the prop health drill's join arm (the CLIENT): never set. The watch on prop_C's loadData does not write the "
    "health the client last took back after the game's own init, so a record applied after the host's health leaves the copy at "
    "its full figure and the drill must say FAIL (the joiner reads max).")
