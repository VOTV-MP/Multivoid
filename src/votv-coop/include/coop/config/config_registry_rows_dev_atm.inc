// coop/config/config_registry_rows_dev_atm.inc -- the [dev] rows of the ATM drill (coop/dev/atm_drill) and its red arms.
// Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(atm_drill, "atm_drill", "dev", "off", "off|withdraw|deposit|twice|forge|stow|busy|short", "VOTVCOOP_ATM_DRILL",
    "Drill (the host and client 1; `rig: VERDICT atm`): a client's ATM use is the host's. Slot 1 walks to the nearest "
    "ATM. withdraw -- two 100-point bills from the screen: the host must run the withdrawal, take its price, and "
    "both bills must stand by the ATM. deposit -- the screen's first bill, stood by the host and taken by slot 1, used "
    "on the ATM: the host must pay it. twice -- the same bill asked twice at once: agreed once. forge -- a withdrawal whose "
    "bill list is not the host's: the host must refuse it. stow -- the bill put away as it is asked: agreed, nothing "
    "paid. busy -- two withdrawals in one tick: one run, one refused. short -- a withdrawal over the balance: refused. "
    "It MUTATES the world (the balance, the bills, the pockets).")
CFG_FLAG(atm_intent_off, "atm_intent_off", "dev", false, "VOTVCOOP_ATM_INTENT_OFF",
    "Developer red arm (both peers) of the withdraw and deposit arms: the ATM lane is off, so a client's withdrawal and "
    "deposit run on its own copy alone and the host runs none (FAIL).")
CFG_FLAG(atm_spend_off, "atm_spend_off", "dev", false, "VOTVCOOP_ATM_SPEND_OFF",
    "Developer red arm (the host) of the twice arm: one hold of a bill is not counted as spent, so it is agreed twice (FAIL).")
CFG_FLAG(atm_list_check_off, "atm_list_check_off", "dev", false, "VOTVCOOP_ATM_LIST_CHECK_OFF",
    "Developer red arm (the host) of the forge arm: a withdrawal's bill list is not checked against the host's own "
    "screen, so the forged one runs (FAIL).")
CFG_FLAG(atm_pay_at_grant, "atm_pay_at_grant", "dev", false, "VOTVCOOP_ATM_PAY_AT_GRANT",
    "Developer red arm (the host) of the stow arm: a deposit is paid as it is agreed, before the asker's word, so the "
    "bill put away is paid too (FAIL).")
CFG_FLAG(atm_busy_off, "atm_busy_off", "dev", false, "VOTVCOOP_ATM_BUSY_OFF",
    "Developer red arm (the host) of the busy arm: a busy ATM takes another withdrawal, so the price is taken twice for "
    "one run (FAIL).")
CFG_FLAG(atm_short_off, "atm_short_off", "dev", false, "VOTVCOOP_ATM_SHORT_OFF",
    "Developer red arm (the host) of the short arm: the balance is not checked, so a withdrawal over it runs (FAIL).")
