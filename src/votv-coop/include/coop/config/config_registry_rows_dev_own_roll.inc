// coop/config/config_registry_rows_dev_own_roll.inc -- the [dev] drill and red arms of the level's own rolls, which are the
// host's (coop/world/spawn_authority). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(own_roll_red, "own_roll_red", "dev", "off", "off|rows|shove|seen|fire_birth|fire_count|fire_end", "VOTVCOOP_OWN_ROLL_RED",
    "Developer red arms of the level's own rolls: never set; each removes one half. seen (the HOST): a push at a prop the "
    "picked guest looks toward is let through. rows (the CLIENT): its game is left "
    "without the refusals of those rolls, so they run there. shove (the HOST): a thrown prop's push is let through without "
    "the prop being handed to the drive stream, so it flies on the host alone. fire_birth (both): the green fire is off the "
    "world-actor list, so no mirror of it is made. fire_count (the HOST): the touches left are not sent. fire_end (the "
    "CLIENT): the host's destroy ends a copy that is in its own ending.")

CFG_ENUM(own_roll_drill, "own_roll_drill", "dev", "off", "off|run", "VOTVCOOP_OWN_ROLL_DRILL",
    "Drill of the level's own rolls and the green fire (the host and one client started late; net.cheats=1; "
    "`rig: VERDICT ownroll`): the fire raised and half put out before the client comes, its rolls refused there, what the "
    "host's bear reaching it, a thrown prop among the base's, the client's spray, and the fire's ending. It MUTATES the "
    "world: the clock to day 8, props spawned, the fire put out.")
