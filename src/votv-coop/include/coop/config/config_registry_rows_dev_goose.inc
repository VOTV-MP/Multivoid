// coop/config/config_registry_rows_dev_goose.inc -- the [dev] rows of the goose drill (coop/dev/goose_drill) and its red
// arms (coop/dev/goose_red). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(goose_drill, "goose_drill", "dev", false, "VOTVCOOP_GOOSE_DRILL",
    "Drill (the host and its first guest). The host goes to the KPP gate and lays a goose plush beside the guest, the "
    "guest grabs it and gives it a lethal hit: the host must bear the Rufus and the guest must see as many. The host then "
    "puts three Rufus round the guest: they must grab and hurt the guest by the host's word alone, and never the host. "
    "Their end must take the guest's copies. A guard keeps both alive. Ends on rig: VERDICT goose PASS|FAIL|INVALID, said "
    "at the event that decides it; a bound says INVALID only. Its reds: break_request_off and mirror_brain_red=rufus_C on "
    "the guest, goose_red on the host; each must say FAIL.")
CFG_ENUM(goose_red, "goose_red", "dev", "off", "off|serve|hit", "VOTVCOOP_GOOSE_RED",
    "Developer red arms of the goose drill: never set (HOST). 'serve': a Rufus is not answered with the player it goes "
    "for. 'hit': its hurt on a guest is not sent.")
