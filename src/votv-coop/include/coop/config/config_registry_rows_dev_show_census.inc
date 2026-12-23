// coop/config/config_registry_rows_dev_show_census.inc -- the [dev] row of the census of what creatures show,
// included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(show_census, "show_census", "dev", "off",
    "off|log|drill",
    "VOTVCOOP_SHOW_CENSUS",
    "[dev] A census of what creatures show, on the host: the creature shows' scope marks and pre hooks on the sound, "
    "particle, montage and component natives, each creature show said at its 1st, 2nd, 4th ... time; read by "
    "coop/dev/show_census.h. It changes nothing the game does. drill (BOTH peers, VOTVCOOP_CAN_DIR on both; MUTATES "
    "the world: creatures raised and destroyed, the clock, rain, lights) also drives it and the host says `rig: "
    "VERDICT showcensus PASS|INVALID`.")
