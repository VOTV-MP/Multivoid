// coop/config/config_registry_rows_dev_money_counts.inc -- the [dev] rows of the money count: its drill (coop/dev/money_drill)
// and its red arms. Included by config_registry_rows_dev_siblings.inc after the ATM's rows. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(money_drill, "money_drill", "dev", "off", "off|ways|restart", "VOTVCOOP_MONEY_DRILL",
    "Drill (the host and client 1; `rig: VERDICT money`, said by the host): what the host counts of a guest's money items. "
    "ways: slot 1 walks to the nearest ATM and runs the legs of coop/dev/money_drill.h, the host stands the bills, the backpack "
    "and the basket and judges each leg at its event. restart (with the rig's rehost, not a fresh world): life 1 puts a staged "
    "and a real bill away and the host saves and logs [MONEY-DRILL] host life 1 DONE; after the host's restart the staged one "
    "must be refused and the real one paid. Guests keep their default rights. It MUTATES the world.")

CFG_ENUM(money_counts_red, "money_counts_red", "dev", "off", "off|open|nofield|noback|keep_reserved|flat",
    "VOTVCOOP_MONEY_COUNTS_RED",
    "Developer red arm (the HOST) of the drill legs on what the host counts of a guest's money items: never set. open: every way "
    "out is allowed, counted or not. nofield: the stored profile's own count is not read, the money records of its blob are "
    "counted instead. noback: a prop a guest placed and took back is not counted again. keep_reserved: a reserved unit is "
    "never given back. flat: what lies inside a taken record or a taken prop is not counted.")
