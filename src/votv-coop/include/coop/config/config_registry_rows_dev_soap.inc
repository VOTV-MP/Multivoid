// coop/config/config_registry_rows_dev_soap.inc -- the [dev] rows of the soap drill (coop/dev/soap_drill). Included by
// config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_FLAG(soap_drill, "soap_drill", "dev", false, "VOTVCOOP_SOAP_DRILL",
    "Drill, a soap bar's uses are the host's (coop/dev/soap_drill.h; host and one client): the host stands a bar with 2 uses "
    "beside the client, the client uses it twice on a dry sponge in its hand; both copies must read 1, then the bar must be gone "
    "on both. The host says 'rig: VERDICT soap'. Red: soap_red. MUTATES the world.")
CFG_ENUM(soap_red, "soap_red", "dev", "off", "off|ask", "VOTVCOOP_SOAP_RED",
    "Red arm of the soap drill (client): ask, its use of a shared soap bar runs on its own copy, unasked. The drill must say "
    "'rig: VERDICT soap FAIL' with the host's bar still at 2.")
