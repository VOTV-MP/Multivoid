// coop/config/config_registry_rows_dev_dish_server.inc -- the [dev] rows of the servers' respawn drill, included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_STRING(dish_server_drill, "dish_server_drill", "dev", "", "VOTVCOOP_DISH_SERVER_DRILL", false,
    "Autonomous drill (BOTH peers, VOTVCOOP_CAN_DIR on both; MUTATES the world): measure reads what the dishes' "
    "respawnServer does to the server boxes of both peers, printed as `dish_server_drill: TABLE` lines, read by "
    "coop/dev/dish_server_drill.h. The host says `rig: VERDICT dish_server_drill PASS -- measured|INVALID`; it needs the "
    "rig's --rejoin at the line `dish_server_drill: the guest is ready to be relaunched`.")
CFG_STRING(farm_red, "farm_red", "dev", "", "VOTVCOOP_FARM_RED", false,
    "Red arm of the servers' respawn drill (BOTH peers): `list` names the boxes of the gamemode's server list alone, "
    "without the dishes' own boxes that the list lacks (coop/interactables/server_farm), so a box a dish remade is in "
    "no message. Empty: off.")
CFG_FLAG(gate_red, "gate_red", "dev", false, "VOTVCOOP_GATE_RED",
    "Red arm of the servers' respawn drill (the guest): a connected client's repair of the whole world runs on its own "
    "world instead of being refused (coop/interactables/world_repair).")
