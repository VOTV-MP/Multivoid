// coop/config/config_registry_rows_dev_jointed.inc -- the [dev] rows of a jointed prop's damage (coop/props/prop_pry_sync,
// coop/props/hit_target_prop): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its end, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(jointed_damage_off, "jointed_damage_off", "dev", false, "VOTVCOOP_JOINTED_DAMAGE_OFF",
    "Developer red arm of the jointed damage drill, set on every peer: never set. A client's swing at a jointed prop (the "
    "basement's secret wall) runs no damage on the host's copy, as before: the drill must say FAIL.")
CFG_ENUM(jointed_damage_drill, "jointed_damage_drill", "dev", "off", "off|run", "VOTVCOOP_JOINTED_DAMAGE_DRILL",
    "Drill (every peer, three players): a client's swing breaks the secret wall for everyone. The host lays a wall of one "
    "swing's health before slot 1, which swings a crowbar at its copy. The host's copy must break, slot 1's copy must be "
    "freed with the host's joints broken, and so must slot 2's, joining after. The host says `rig: VERDICT jointed "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. Red jointed_damage_off. Lines tagged [JOINTED-DRILL].")
