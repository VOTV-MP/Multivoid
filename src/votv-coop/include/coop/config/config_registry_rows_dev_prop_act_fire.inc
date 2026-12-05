// coop/config/config_registry_rows_dev_prop_act_fire.inc -- the [dev] rows of the fire drill (fire is the host's, on
// coop/props/prop_act_fire): its red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(fire_client_runs_on, "fire_client_runs_on", "dev", false, "VOTVCOOP_FIRE_CLIENT_RUNS_ON",
    "Developer red arm of the fire drill's fire arm (the CLIENT): never set. A client's copy of a burning prop runs its own fire "
    "(the flammable's tick, spread, ignite and extinguish are not cancelled), so the drill must say FAIL at the first copy tick or "
    "spread that runs.")
CFG_FLAG(fire_player_off, "fire_player_off", "dev", false, "VOTVCOOP_FIRE_PLAYER_OFF",
    "Developer red arm of the fire drill's fireplayer arm (the HOST): never set. The host's fire that reaches a client's puppet is "
    "not delivered to that client (its ignite is refused on the puppet and no hit is sent), so the client's own player never burns "
    "and the drill must say FAIL (the host's fire reached the puppet and no hit was delivered to its owner).")
CFG_FLAG(fire_ask_off, "fire_ask_off", "dev", false, "VOTVCOOP_FIRE_ASK_OFF",
    "Developer red arm of the fire drill's fireask arm (the CLIENT): never set. A client's light on a prop is taken as the player's "
    "and cancelled on its copy, then dropped instead of sent, so the host never lights its own copy and the drill must say FAIL "
    "(the light was dropped before it was sent).")
