// coop/config/config_registry_rows_dev_own_health.inc -- the [dev] rows of a fish's and a grunt's own health
// (coop/props/hit_target_prop, coop/props/prop_act_critter): the drill and its red arms. Included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(own_health_off, "own_health_off", "dev", "0", "0|host|keep", "VOTVCOOP_OWN_HEALTH_OFF",
    "Developer red arms of the fish and grunt drill: never set. host (the HOST): a client's hit on a fish or a grunt takes "
    "nothing from the host's copy, as before: the fish kill must say FAIL. keep (a CLIENT): its copy of a grunt dies by "
    "itself: the grunt wound must say FAIL.")
CFG_ENUM(own_health_drill, "own_health_drill", "dev", "off", "off|run", "VOTVCOOP_OWN_HEALTH_DRILL",
    "Drill (every peer): slot 1 hits a fish and a grunt of the host's with a crowbar, first one that the host's copy "
    "outlives, then one that kills it, and shoots a second grunt dead with a shotgun. A wound must leave slot 1's copy "
    "alive, a kill must end every copy, and slot 2, joining after, must see the fish dead. The host says `rig: VERDICT "
    "own-health PASS|FAIL|INVALID`; a bound passing says INVALID. Reds: own_health_off, prop_act_port_gate_off (slot 1: "
    "the fish wound), prop_act_port_tell_off (the host: the fish kill). Lines tagged [OWN-HEALTH].")
