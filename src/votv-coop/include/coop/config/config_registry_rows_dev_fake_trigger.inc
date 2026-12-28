// coop/config/config_registry_rows_dev_fake_trigger.inc -- the [dev] rows of a client's fakeGrays trigger
// (coop/interactables/serverbox_sync): its drill and red arm. Included by config_registry_rows_dev_siblings.inc at its
// end, so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(fake_trigger_ask_off, "fake_trigger_ask_off", "dev", false, "VOTVCOOP_FAKE_TRIGGER_ASK_OFF",
    "Developer red arm of the fakeGrays trigger drill (a CLIENT): never set. A client's fakeGrays trigger is refused with "
    "no ask, so its break and zero reach no machine, as before, and the drill must say FAIL "
    "(coop/interactables/serverbox_sync).")
CFG_ENUM(fake_trigger_drill, "fake_trigger_drill", "dev", "off", "off|run", "VOTVCOOP_FAKE_TRIGGER_DRILL",
    "Drill (BOTH peers): a client's fakeGrays trigger breaks the host's server. The host fixes the trigger's dish's "
    "server and gives the dish a calibration; slot 1 walks to its trigger and runs its runTrigger. The host says `rig: "
    "VERDICT faketrigger PASS|FAIL|INVALID`: PASS when the host's server is broken and its dish zeroed; a bound passing "
    "says INVALID. Red fake_trigger_ask_off. Lines tagged [FAKETRIG-DRILL].")
