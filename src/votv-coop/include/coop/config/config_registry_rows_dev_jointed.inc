// coop/config/config_registry_rows_dev_jointed.inc -- the [dev] rows of a jointed prop's damage (coop/props/prop_pry_sync,
// coop/props/hit_target_prop): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(jointed_damage_off, "jointed_damage_off", "dev", "0", "0|1|forced", "VOTVCOOP_JOINTED_DAMAGE_OFF",
    "Developer red arms of the jointed damage drill, set on every peer: never set. 1: a client's swing at a static fixture "
    "piece (the basement's secret wall) runs no damage on the host's copy, as before: the drill must say FAIL. forced: the "
    "swing at any jointed prop takes the host-damage branch, which does nothing for a radiator or a security TV, so the "
    "guest's copy moves alone: the radiator leg must say FAIL.")
CFG_ENUM(jointed_damage_drill, "jointed_damage_drill", "dev", "off", "off|run", "VOTVCOOP_JOINTED_DAMAGE_DRILL",
    "Drill (every peer, three players): a client's swing breaks the secret wall for everyone, and a swing at a loose "
    "radiator moves it for everyone. The host lays a wall of one swing's health before slot 1, which swings a crowbar at "
    "its copy: the host's copy must break all its joints, and so must slot 1's and slot 2's, joining after. Then the host "
    "pries a radiator loose, slot 1 swings at it and pushes it as the game's attack does, and both copies must come to "
    "rest within 5 cm. The host says `rig: VERDICT jointed PASS|FAIL|INVALID`; a bound passing says INVALID. Reds "
    "jointed_damage_off=1 and =forced. Lines tagged [JOINTED-DRILL].")
