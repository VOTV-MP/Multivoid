// coop/config/config_registry_rows_dev_shrimp.inc -- the [dev] rows of the Arirals' shrimp eater
// (coop/world/shrimp_eater): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(shrimp_keep_off, "shrimp_keep_off", "dev", "off", "off|near|view|second", "VOTVCOOP_SHRIMP_KEEP_OFF",
    "Developer red arms of the shrimp eater drill (the HOST): never set. `near` and `view` leave that one reason for "
    "keeping a shrimp out, so the drill must say FAIL at leg 1 and at leg 2; `second` answers only the first "
    "attempt of an eat, so it must say FAIL at leg twice.")
CFG_FLAG(shrimp_client_eats, "shrimp_client_eats", "dev", false, "VOTVCOOP_SHRIMP_CLIENT_EATS",
    "Developer red arm of the shrimp eater drill (the GUEST): never set. The client's eat is not refused and runs as "
    "the game makes it, so the drill must say FAIL (the guest's own eat takes its copy, leg 4).")
CFG_ENUM(shrimp_eater_drill, "shrimp_eater_drill", "dev", "off", "off|run", "VOTVCOOP_SHRIMP_EATER_DRILL",
    "Drill (BOTH peers), the Arirals' shrimp is judged when it is eaten (coop/world/shrimp_eater): the guest walks "
    "to the base's bed (the director), the host stays and lays its own shrimp for five legs, each one call of the "
    "eater's eat, made as on day 13 for that call alone: kept beside the guest, kept in the guest's view, eaten with "
    "one empty pack on both peers when alone, refused on the guest's own eater, and both attempts of one eat judged. "
    "The host says `rig: VERDICT shrimp-eater PASS|FAIL|INVALID`; a bound passing says INVALID. It MUTATES the world "
    "(shrimp laid, empty packs left); run it on a fresh host world. Lines tagged [SHRIMP-DRILL].")
