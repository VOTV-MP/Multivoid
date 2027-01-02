// coop/config/config_registry_rows_dev_money_counts.inc -- the [dev] row of the money count's red arms. Included by
// config_registry_rows_dev_siblings.inc after the ATM's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(money_counts_red, "money_counts_red", "dev", "off", "off|open|nofield|noback|keep_reserved", "VOTVCOOP_MONEY_COUNTS_RED",
    "Developer red arm (the HOST) of the drill legs on what the host counts of a guest's money items: never set. open: every way "
    "out is allowed, counted or not. nofield: the stored profile's own count is not read, the money records of its blob are "
    "counted instead. noback: a prop a guest placed and took back is not counted again. keep_reserved: a reserved unit is "
    "never given back.")
