// coop/config/config_registry_rows_dev_krampus.inc -- the [dev] rows of Krampus on a client (coop/creatures/npc_mirror_brain,
// coop/creatures/npc_world_enum): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(krampus_park_off, "krampus_park_off", "dev", false, "VOTVCOOP_KRAMPUS_PARK_OFF",
    "Developer red arm of the Krampus drill's copy arm (BOTH peers): never set. Krampus is no parked family, as before: a "
    "client's copy runs its own graph and stabs that machine's player, and the host's stab on a puppet is not delivered "
    "(coop/creatures/npc_mirror_brain). The drill must say FAIL.")
CFG_FLAG(krampus_fireball_off, "krampus_fireball_off", "dev", false, "VOTVCOOP_KRAMPUS_FIREBALL_OFF",
    "Developer red arm of the Krampus drill's fire arm (the HOST): never set. The Krampus's row is left out of the deferred "
    "spawn catch, so its fireballs fly on the host alone and the drill must say FAIL (coop/creatures/npc_world_enum).")
CFG_ENUM(krampus_drill, "krampus_drill", "dev", "off", "off|copy|fire", "VOTVCOOP_KRAMPUS_DRILL",
    "Drill (BOTH peers): Krampus on a client. copy: the host makes a Krampus 8 m past slot 1 and holds it; slot 1 runs its "
    "copy's own stab read, walks onto it (the director) and runs the copy's stab-radius overlap entry, as an overlap "
    "would; its copy must punch it none (red krampus_park_off). fire: "
    "the host makes a Krampus 12 m past slot 1 and runs its throw three times, 6 s apart; slot 1 must hold at least one "
    "fireball (red krampus_fireball_off). The host says `rig: VERDICT krampus PASS|FAIL|INVALID`; a bound passing says "
    "INVALID. Lines tagged [KRAMPUS-DRILL].")
