// coop/config/config_registry_rows_dev_prank.inc -- the [dev] rows of the eventer's salt pile, oil stains and jumping alien
// (coop/world/prank_sync, coop/creatures/npc_world_enum, coop/world/spawn_authority): their drill and red arms. Included by
// config_registry_rows_dev_siblings.inc at its end, so each row keeps its place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_FLAG(prank_alien_off, "prank_alien_off", "dev", false, "VOTVCOOP_PRANK_ALIEN_OFF",
    "Developer red arm of the prank drill's alien arm (BOTH peers): never set. prank_sync takes no watch on the alien, so the "
    "host's show is not sent and a client's copy stays hidden, as it was born: the drill must say FAIL.")
CFG_FLAG(prank_alien_row_off, "prank_alien_row_off", "dev", false, "VOTVCOOP_PRANK_ALIEN_ROW_OFF",
    "Developer red arm of the prank drill's alien arm (BOTH peers): never set. spawn_authority leaves the alien's three rows "
    "out, so a client's copy runs its own begin play, box and throw and the drill must say FAIL (none refused).")
CFG_FLAG(prank_join_off, "prank_join_off", "dev", false, "VOTVCOOP_PRANK_JOIN_OFF",
    "Developer red arm of the prank drill's join arm (the HOST): never set. A joiner is sent no shown alien at its "
    "world-ready, so its copy stays hidden and the drill must say FAIL.")
CFG_FLAG(prank_catch_off, "prank_catch_off", "dev", false, "VOTVCOOP_PRANK_CATCH_OFF",
    "Developer red arm of the prank drill's salt and oil arms (the HOST): never set. The salt pile and the oil stains are left "
    "out of the deferred spawn catch, so they stand on the host alone and the drill must say FAIL (count=0).")
CFG_ENUM(prank_drill, "prank_drill", "dev", "off", "off|alien|join|salt|oil", "VOTVCOOP_PRANK_DRILL",
    "Drill (every peer, the same value; host, slot 1 and, for join, slot 2 joining after slot 1's join window): the eventer's "
    "salt pile, oil stains and jumping alien reach every player. The host runs the event through the eventer; the verdict is "
    "'rig: VERDICT prank PASS|FAIL|INVALID' on the host, judged at the client's word, a bound passing says INVALID. alien: the "
    "host's alien shows by its own box, and slot 1's copy must show with its own begin play refused (reds prank_alien_off, "
    "prank_alien_row_off). join: the alien shows before slot 2 joins, and slot 2's copy must show (red prank_join_off). salt, "
    "oil: slot 1 must hold a new copy of the salt pile or of the stains, counted against what it held before (red prank_catch_off). Lines tagged [PRANK-DRILL].")
