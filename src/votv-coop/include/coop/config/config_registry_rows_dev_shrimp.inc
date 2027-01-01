// coop/config/config_registry_rows_dev_shrimp.inc -- the [dev] rows of the Arirals' shrimp eater
// (coop/world/shrimp_eater): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(shrimp_keep_off, "shrimp_keep_off", "dev", false, "VOTVCOOP_SHRIMP_KEEP_OFF",
    "Developer red arm of the shrimp eater drill (the HOST): never set. The host's eat is never refused for a client's "
    "player, so the drill must say FAIL (the shrimp beside the guest eaten, leg 1).")
CFG_FLAG(shrimp_client_eats, "shrimp_client_eats", "dev", false, "VOTVCOOP_SHRIMP_CLIENT_EATS",
    "Developer red arm of the shrimp eater drill (the GUEST): never set. The client's eat is not refused and runs as "
    "the game makes it, so the drill must say FAIL (the guest's own eat takes its copy, leg 4).")
CFG_ENUM(shrimp_eater_drill, "shrimp_eater_drill", "dev", "off", "off|run", "VOTVCOOP_SHRIMP_EATER_DRILL",
    "Drill (BOTH peers), the Arirals' shrimp is judged when it is eaten (coop/world/shrimp_eater): the guest walks "
    "to the base's bed (the director), the host stays, sets the day to 13 and lays its own shrimp for four legs, each "
    "one call of the eater's eat: kept beside the guest, kept in the guest's view, eaten with one empty pack on both "
    "peers when alone, and refused on the guest's own eater. The host says `rig: VERDICT shrimp-eater "
    "PASS|FAIL|INVALID`; a bound passing says INVALID. It MUTATES the world (the day, shrimp laid, one empty pack "
    "left); run it on a fresh host world. Lines tagged [SHRIMP-DRILL].")
