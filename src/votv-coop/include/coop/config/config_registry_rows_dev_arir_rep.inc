// coop/config/config_registry_rows_dev_arir_rep.inc -- the reputation drill's row and its reds (coop/world/arir_rep_sync).
CFG_ENUM(arir_rep_red, "arir_rep_red", "dev", "off", "off|own|wake_off|ask_off|hand_off|reach_off|pace_off", "VOTVCOOP_ARIR_REP_RED",
    "Developer red arms of the Arirals' reputation: never set. own: a client's own changes run on its copy. wake_off: the "
    "host pays no client's wake. ask_off: a client tells no swing. hand_off: the host asks for no tool in the sender's "
    "hand. reach_off: it takes a swing beside an Ariral far away. pace_off: it runs every swing told, at once.")
CFG_ENUM(arir_rep_drill, "arir_rep_drill", "dev", "off", "off|green|value|wake|swing|notool|far|burst|third", "VOTVCOOP_ARIR_REP_DRILL",
    "Drill (BOTH peers, a host and one guest, VOTVCOOP_CAN_DIR absolute): the Arirals' reputation must be the host's on "
    "both, moved by a guest's wake and swing, and asks the host must refuse are refused. It MUTATES the world. green runs "
    "every leg but third, a leg's name that one; third waits for a third player, whose own log says what it was sent.")
