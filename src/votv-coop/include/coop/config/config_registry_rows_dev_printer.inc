// coop/config/config_registry_rows_dev_printer.inc -- the [dev] rows of the 3D printer lane: the model seam of a shared-library
// rig and the red arm of the stand-in. Included by config_registry_rows_dev_siblings.inc after the roach rows. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(printer_model_fake, "printer_model_fake", "dev", "off", "off|missing|differs", "VOTVCOOP_PRINTER_MODEL_FAKE",
    "Developer seam (default off; per peer): the rig's game copies share one asset folder, so this peer is told to read as "
    "lacking every printer model (missing) or as holding another copy of each (differs). Either way the peer builds the "
    "host's print as a box of the host's bounds, in its mirror and in the object, instead of the model from its own file.")
CFG_FLAG(printer_standin_off, "printer_standin_off", "dev", false, "VOTVCOOP_PRINTER_STANDIN_OFF",
    "Developer red arm of the printer drill's stand-in (the peer that lacks the model): never set. No box is built, so the "
    "printed object has no shape, and the drill's trace from the player's eye passes through where it stands and says FAIL.")
