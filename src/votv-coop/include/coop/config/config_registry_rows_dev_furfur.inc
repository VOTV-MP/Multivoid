// coop/config/config_registry_rows_dev_furfur.inc -- the [dev] rows of the Furfur lanes (coop/creatures/furfur_sight,
// furfur_haunt) and their drill (coop/dev/furfur_drill): the drill and its red arms. Included by
// config_registry_rows_dev_siblings.inc after the browser resize rows, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(furfur_drill, "furfur_drill", "dev", "off", "off|seen|haunt|forged|join|skull|all", "VOTVCOOP_FURFUR_DRILL",
    "Drill (EVERY peer, the same value; three players, slot 2 joining after slot 1): the Furfur haunts one player and that "
    "player's sighting is the host's. The host says each arm's verdict, 'rig: VERDICT furfur-<arm> PASS|FAIL|INVALID', at its own lane's event or at a "
    "client's word; a bound says only INVALID. seen: a Furfur 6 m from slot 1 haunts it and shows, the host's own sight test held; "
    "PASS when slot 1's sighting vanishes the host's Furfur. haunt: the same Furfur; FAIL when the host draws it, PASS when slot "
    "1's copy shows at the host's word. forged: a shown Furfur haunting the host, named by slot 1 in a FurfurSeen of its own; PASS "
    "when the host refuses it and its Furfur still shows. join: slot 2 joins while slot 1's Furfur shows; PASS when its copy's own "
    "move is refused. skull: slot 1 drops a wend skull, the host lays it at its own feet and lights it; PASS when its ten haunt "
    "slot 1. all: the five in turn, seen, haunt, forged, skull and join, each said under its own tag furfur-<arm>, and the host's drill says batch DONE after the last. Reds: furfur_sight_off on slot 1 (seen), furfur_haunt_off on every peer (haunt), furfur_sight_judge_off on the host "
    "(forged), furfur_copy_own_off on slot 2 (join), furfur_burner_off on the host (skull).")
CFG_FLAG(furfur_sight_off, "furfur_sight_off", "dev", false, "VOTVCOOP_FURFUR_SIGHT_OFF",
    "Developer red arm of the Furfur drill's seen arm (the CLIENT): never set. A client's copy of the Furfur that meets its "
    "disappear neither fades nor asks the host, so the host's Furfur stays and the drill must say FAIL.")
CFG_FLAG(furfur_sight_judge_off, "furfur_sight_judge_off", "dev", false, "VOTVCOOP_FURFUR_SIGHT_JUDGE_OFF",
    "Developer red arm of the Furfur drill's forged arm (the HOST): never set. The host's judge of a client's sighting skips its "
    "haunt and shown checks, so a sighting of a Furfur that haunts another player vanishes it and the drill must say FAIL.")
CFG_FLAG(furfur_haunt_off, "furfur_haunt_off", "dev", false, "VOTVCOOP_FURFUR_HAUNT_OFF",
    "Developer red arm of the Furfur drill's haunt arm (EVERY peer): never set. No Furfur haunts a client: the host draws every "
    "one and tells no client, so the drill must say FAIL.")
CFG_FLAG(furfur_copy_own_off, "furfur_copy_own_off", "dev", false, "VOTVCOOP_FURFUR_COPY_OWN_OFF",
    "Developer red arm of the Furfur drill's join arm (the CLIENT): never set. A client's copy of the Furfur runs its own move "
    "and appear, placing and showing itself by this player's camera, and the drill must say FAIL.")
CFG_FLAG(furfur_burner_off, "furfur_burner_off", "dev", false, "VOTVCOOP_FURFUR_BURNER_OFF",
    "Developer red arm of the Furfur drill's skull arm (the HOST): never set. A burning wend skull's Furfurs haunt the player "
    "nearest it, whoever burned it, so the drill must say FAIL.")
