// coop/config/config_registry_rows_dev_soltomia.inc -- the [dev] rows of the garage Soltomia lane: its red arms. Included
// by config_registry_rows_dev_siblings.inc after the roach rows, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(soltomia_send_off, "soltomia_send_off", "dev", false, "VOTVCOOP_SOLTOMIA_SEND_OFF",
    "Developer red arm of the Soltomia drill (host): never set. The host's Soltomia sends no show and no opened (EventCue "
    "110-112) from its box and its door, so the show arm must say FAIL at the client's first answer: it holds no copy.")
CFG_FLAG(soltomia_join_off, "soltomia_join_off", "dev", false, "VOTVCOOP_SOLTOMIA_JOIN_OFF",
    "Developer red arm of the Soltomia drill (host): never set. The host sends a joiner no Soltomia at its ready edge, so "
    "the join arm must say FAIL: the rejoined client holds no copy.")
