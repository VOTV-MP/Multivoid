// coop/config/config_registry_rows_dev_atm.inc -- the [dev] rows of the ATM and award drill (coop/dev/atm_drill) and its
// red arms. Included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(atm_drill, "atm_drill", "dev", "off", "off|withdraw|deposit|forge|award", "VOTVCOOP_ATM_DRILL",
    "Drill (the host and client 1; `rig: VERDICT atm`): a client's ATM use and an award are the host's. Slot 1 walks to "
    "the nearest ATM. withdraw -- two 100-point bills from the screen: the host must run the withdrawal and take its "
    "price. deposit -- the screen's first bill held and used on the ATM: the host must pay it. forge -- a withdrawal "
    "whose bill list is not the host's: the host must refuse it. award -- an entry that pays an award, completed by slot "
    "1 and then by the host: paid once, the duplicate refused. It MUTATES the world (the balance, the bills).")
CFG_FLAG(atm_intent_off, "atm_intent_off", "dev", false, "VOTVCOOP_ATM_INTENT_OFF",
    "Developer red arm (both peers) of the withdraw and deposit arms: the ATM lane is off, so a client's withdrawal and "
    "deposit run on its own copy alone and the host runs none (FAIL).")
CFG_FLAG(atm_list_check_off, "atm_list_check_off", "dev", false, "VOTVCOOP_ATM_LIST_CHECK_OFF",
    "Developer red arm (the host) of the forge arm: a withdrawal's bill list is not checked against the host's own "
    "screen, so the forged one runs (FAIL).")
CFG_FLAG(award_share_off, "award_share_off", "dev", false, "VOTVCOOP_AWARD_SHARE_OFF",
    "Developer red arm (both peers) of the award arm: the award watch is off, so a client's award pays its own mirror "
    "alone and nothing is claimed of the host (FAIL).")
