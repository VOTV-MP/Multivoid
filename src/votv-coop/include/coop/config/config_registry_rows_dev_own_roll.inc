// coop/config/config_registry_rows_dev_own_roll.inc -- the [dev] red arms of the level's own rolls, which are the host's
// (coop/world/spawn_authority). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(own_roll_red, "own_roll_red", "dev", "off", "off|rows|shove|seen|fire_birth|fire_count|fire_end", "VOTVCOOP_OWN_ROLL_RED",
    "Developer red arms of the level's own rolls: never set; each removes one half. seen (the HOST): a push at a prop the "
    "picked guest looks toward is let through. rows (the CLIENT): its game is left "
    "without the refusals of those rolls, so they run there. shove (the HOST): a thrown prop's push is let through without "
    "the prop being handed to the drive stream, so it flies on the host alone. fire_birth (both): the green fire is off the "
    "world-actor list, so no mirror of it is made. fire_count (the HOST): the touches left are not sent. fire_end (the "
    "CLIENT): the host's destroy ends a copy that is in its own ending.")
