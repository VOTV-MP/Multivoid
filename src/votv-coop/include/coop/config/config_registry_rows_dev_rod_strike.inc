// coop/config/config_registry_rows_dev_rod_strike.inc -- the lightning rod drill's row and its reds (coop/world/rod_strike).
CFG_ENUM(rod_strike_red, "rod_strike_red", "dev", "off", "off|ask_off|echo|hand_off|aim_off|pace_off", "VOTVCOOP_ROD_STRIKE_RED",
    "Developer red arms of a guest's lightning rod: never set. ask_off: a guest's rod strikes on its machine alone. echo: "
    "the host shows the guest its own strike a second time. hand_off: the host asks for no rod in the guest's hand. "
    "aim_off: it takes a line the guest does not look along. pace_off: it makes every strike asked, at once.")
CFG_ENUM(rod_strike_drill, "rod_strike_drill", "dev", "off", "off|green|strike|notool|aside|burst|third", "VOTVCOOP_ROD_STRIKE_DRILL",
    "Drill (BOTH peers, a host and one guest, VOTVCOOP_CAN_DIR absolute): a guest's lightning rod must strike the host's "
    "world once, and asks the host must refuse are refused. green runs every leg but third, a leg's name that one; "
    "third waits for a third player, whose own log says whether it saw the strike.")
