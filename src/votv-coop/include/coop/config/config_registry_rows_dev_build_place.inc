// coop/config/config_registry_rows_dev_build_place.inc -- the build place drill's rows and its reds (coop/building/build_place).
CFG_ENUM(build_place_red, "build_place_red", "dev", "off", "off|ask_off|tool_off|reach_off|held_off|push_off|memory_off|drop_scope_off|dismantle_off|surface_off",
    "VOTVCOOP_BUILD_PLACE_RED",
    "Developer red arms of a guest's walls and nails: never set. ask_off: a guest's own tools build on its machine alone. "
    "tool_off: the host asks for no tool in the guest's hand. reach_off: the host builds at any distance. held_off: the "
    "host nails a thing that is held. push_off: it refuses a thing a guest set moving. memory_off: a tool put away no longer counts. "
    "drop_scope_off: a nail the host refuses still drops its loose nail. dismantle_off: a guest's builder takes an unfinished "
    "wall down on its machine alone, its other tools asking. surface_off: the host sticks ceiling stars in mid-air.")
CFG_ENUM(build_place_drill, "build_place_drill", "dev", "off", "off|green", "VOTVCOOP_BUILD_PLACE_DRILL",
    "Drill (BOTH peers, a host and one guest, VOTVCOOP_CAN_DIR absolute; it sets the custom content rule on): a "
    "guest builds a wall, takes it down, fixes one, drives in nails with each tool, sticks ceiling stars and takes down its own and the host's; then asks the host must refuse.")
CFG_STRING(build_place_drill_legs, "build_place_drill_legs", "dev", "", "VOTVCOOP_BUILD_PLACE_DRILL_LEGS", false,
    "Drill, the host: the legs of build_place_drill to run, a comma list; empty runs all of them.")
