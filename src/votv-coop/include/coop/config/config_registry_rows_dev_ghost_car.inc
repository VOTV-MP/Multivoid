// coop/config/config_registry_rows_dev_ghost_car.inc -- the [dev] rows of the ghost car's drill (coop/dev/ghost_car_drill.h).
// Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(ghost_car_drill, "ghost_car_drill", "dev", "off", "off|on", "VOTVCOOP_GHOST_CAR_DRILL",
    "Drill (the host and client 1; `rig: VERDICT ghost-car`): the ghost car's box is run on the client and then on the host, and "
    "the client has the host's car alone; the host's car drives into the client's body, and the client's own player "
    "falls. It MUTATES the world.")
CFG_ENUM(ghost_car_red, "ghost_car_red", "dev", "off", "off|box|hit", "VOTVCOOP_GHOST_CAR_RED",
    "Developer red arms of that drill (both peers; FAIL at the step it names): box leaves the client's own box running, hit "
    "leaves the car's knock-down as it was, refused on a puppet and sent to nobody.")
