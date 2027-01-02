// coop/config/config_registry_rows_dev_egg_pile.inc -- the [dev] rows of the egg pile drill (coop/dev/egg_pile_drill) and its
// red arms (coop/props/prop_act_egg_pile). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(egg_pile_drill, "egg_pile_drill", "dev", "off", "off|run|three", "VOTVCOOP_EGG_PILE_DRILL",
    "Drill (every peer), a guest feeds Wolfgang's egg pile while the host is far (coop/props/prop_act_egg_pile): the host goes "
    "to the KPP gate and stands a hungry nest and its pile by guest 1, who uses a piece of cheese on its copy. The host's nest "
    "must get the food, the cheese must leave the guest's hand, and the egg must fly at the guest. three: a second "
    "guest must get the pile too. The host says `rig: VERDICT eggpile PASS|FAIL|INVALID`; a bound passing says INVALID. "
    "Lines tagged [EGG-DRILL].")
CFG_ENUM(egg_pile_red, "egg_pile_red", "dev", "off", "off|ask|keep|aim", "VOTVCOOP_EGG_PILE_RED",
    "Developer red arms of the egg pile drill: never set. ask (the client): a feed is not asked of the host. keep (the "
    "client): the eaten food stays in the hand. aim (the host): the egg's throw reads the host's own camera. Each must "
    "make the drill say FAIL.")
