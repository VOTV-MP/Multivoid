// coop/config/config_registry_rows_dev_shared_things.inc -- the [dev] row of the drill of the things every player had its own of
// (coop/dev/shared_things_drill). Included by config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(shared_things_drill, "shared_things_drill", "dev", "off", "off|run", "VOTVCOOP_SHARED_THINGS_DRILL",
    "Drill (BOTH peers, a host and one guest): things every player had its own of are the host's. The host stands props by the "
    "guest and changes the dish's base, a lamp and the footprint; the guest uses each prop; the host compares both worlds. It "
    "says `rig: VERDICT things PASS|FAIL|INVALID`; a bound passing says INVALID. Red: "
    "prop_act_port_ask_off (the guest). Lines tagged [THINGS-DRILL].")
