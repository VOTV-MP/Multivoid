// coop/config/config_registry_rows_dev_own_roll.inc -- the [dev] red arms of the level's own rolls, which are the host's
// (coop/world/spawn_authority). Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(own_roll_red, "own_roll_red", "dev", "off", "off|rows|shove|fire_birth|fire_count|fire_end", "VOTVCOOP_OWN_ROLL_RED",
    "Developer red arms of the level's own rolls: never set; each removes one half. rows (the CLIENT): its game is left "
    "without the refusals of those rolls, so they run there. The other values are read by nothing yet.")
