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
CFG_FLAG(fire_hit_off, "fire_hit_off", "dev", false, "VOTVCOOP_FIRE_HIT_OFF",
    "Developer red arm of the fire drill's firehit arm (the CLIENT): never set. A party demon's own hit on a client's copy is "
    "not taken as the player's light: its ignite is cancelled as a world fire and nothing is asked, so the host's demon never "
    "burns and the drill must say FAIL (the hit was not taken as the player's light).")
CFG_FLAG(candle_ask_off, "candle_ask_off", "dev", false, "VOTVCOOP_CANDLE_ASK_OFF",
    "Developer red arm of the roll drill's candle arm (the CLIENT): never set. A laid candle is not taken as the host's, so a "
    "flame lights the client's copy alone and the drill must say FAIL.")
CFG_FLAG(fire_birth_off, "fire_birth_off", "dev", false, "VOTVCOOP_FIRE_BIRTH_OFF",
    "Developer red arm of the fire drill's firec arm (the HOST): never set. A ground fire's spawn is sent with no birth content, so "
    "the client's fire_C mirror is born with the class's size and rate and not the host's, and the drill must say FAIL (the "
    "mirror was not made with the host's vars).")
CFG_ENUM(prop_act_fire_drill, "prop_act_fire_drill", "dev", "off", "off|fire|firec|fireplayer|fireask|firejoin|firehit", "VOTVCOOP_PROP_ACT_FIRE_DRILL",
    "Drill (the host and ONE client, the same value; the join arm with --rejoin and --rejoin-marker 'the client's life is ready'): "
    "fire is the host's and every peer shows it, on prop_act_fire. fire: the host lights a box ahead of its player, the client's "
    "copy shows the host's fire (kind 10 burning=1, its flame particle active) and its own tick and spread are cancelled, then the "
    "host puts the box out and the copy reads out: rig: VERDICT actfire-fire. firec: a bomb bottle broken on the host mints "
    "ground fires and the client's fire_C mirror has the host's extent, size and rate and is lit: actfire-firec. fireplayer: "
    "the host arms a ground fire at the client's puppet and the client's own player burns: actfire-fireplayer. fireask: "
    "the client's lighter on a paper the host spawned before its puppet is asked of the host, whose copy burns, and the client's "
    "copy shows it: actfire-fireask. firejoin: the host lights a box before the joiner's cut and the joiner's copy takes the "
    "fire in the snapshot: actfire-firejoin. firehit: the client's hit on a party demon the host spawned before its puppet is "
    "the player's light, asked of the host, whose demon burns, and the client's copy shows it: actfire-firehit. Reds: "
    "fire_client_runs_on (fire), fire_birth_off (firec), fire_player_off (fireplayer), fire_ask_off (fireask), "
    "prop_act_snapshot_off (firejoin), fire_hit_off (firehit).")
