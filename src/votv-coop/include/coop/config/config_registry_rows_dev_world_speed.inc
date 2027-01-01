// coop/config/config_registry_rows_dev_world_speed.inc -- the [dev] rows of the time clock's world speed
// (coop/world/world_speed_sync): its drill and red arms. Included by config_registry_rows_dev_siblings.inc at its end, so
// each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(world_speed_drill, "world_speed_drill", "dev", "off", "off|run|client", "VOTVCOOP_WORLD_SPEED_DRILL",
    "Drill (every peer, the same value, three players): a time clock's world speed is the host's. run: the host presses a "
    "clock it laid. client: slot 1 takes the clock the host laid beside it and presses its own copy by hand. Then slot 1 "
    "must run at the speed; it rests and wakes and must take it again; slot 2, joining after the turn, must have it; the "
    "host sleeps and wakes, and slot 1 must be back with it. The host says `rig: VERDICT worldspeed PASS|FAIL|INVALID`, the "
    "first wrong reading at once; a bound passing says INVALID. Reds: world_speed_red. Lines tagged [WSPEED-DRILL].")
CFG_ENUM(world_speed_red, "world_speed_red", "dev", "off", "off|apply|rest|join|hostwake", "VOTVCOOP_WORLD_SPEED_RED",
    "Developer red arms of the world speed drill, set on every peer: never set. apply: a client ignores the host's speed. "
    "rest: a client's wake does not take it again. join: a joiner is not sent it. hostwake: the host's wake is not told. "
    "Each must make the drill say FAIL at its own leg.")
