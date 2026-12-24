// coop/config/config_registry_rows_dev_printer.inc -- the [dev] rows of the 3D printer lane: the model seam of a shared-library
// rig, the printer drill and its red arms. Included by config_registry_rows_dev_siblings.inc after the roach rows. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(printer_model_fake, "printer_model_fake", "dev", "off", "off|missing|differs", "VOTVCOOP_PRINTER_MODEL_FAKE",
    "Developer seam (default off; per peer): the rig's game copies share one asset folder, so this peer is told to read as "
    "lacking every printer model (missing) or as holding another copy of each (differs). Either way, with "
    "content.custom=off, the peer builds the host's print as a box of the host's bounds, in its mirror and in the object.")
CFG_FLAG(printer_standin_off, "printer_standin_off", "dev", false, "VOTVCOOP_PRINTER_STANDIN_OFF",
    "Developer red arm of the printer drill's stand-in (the peer that lacks the model): never set. No box is built, so the "
    "printed object has no shape, and the drill's trace from the player's eye passes through where it stands and says FAIL.")
CFG_ENUM(printer_drill, "printer_drill", "dev", "off", "off|host-print|client-print|client-print-revoked|stand-in|stand-in-differs|join-mid",
    "VOTVCOOP_PRINTER_DRILL",
    "Drill (BOTH peers, default off; run with mp.py smoke on a fresh host world, ending on rig: VERDICT printer-drill PASS, FAIL "
    "or INVALID): a 3D print is the host's job and its copy is drawn on the client. Needs rig_asset_folder set on both peers to "
    "the same folder holding the model 'mvtest' (its .obj; tools/rig_media.py): each peer's game holds the asset folder "
    "(coop/dev/rig_asset_folder writes it after each of the game's two copies) and the arm says INVALID when it is not or the model is missing. The host holds a printer (it spawns one "
    "when its world has none); the host starts its New Game with new_game_rules=customContent=1, the rule every join brings to the client. host-print: the host prints; the client's mirror reads the host's reveal "
    "within 5 cm at the same sample number, to the job's end, and holds exactly one product. client-print: the client is "
    "walked to the printer by the director and presses; the host answers 'printing' and runs the job, followed as above. "
    "client-print-revoked: the same press with the host's node multivoid.printer.use withheld from the client, which must "
    "FAIL at the answer (node-refused, hint shown, no job). stand-in: the client is set to printer_model_fake=missing and "
    "content.custom=off, and its product is a box a trace from its player hits; stand-in-differs: the same with "
    "printer_model_fake=differs. join-mid: "
    "the client leaves while the host prints (set --rejoin with --rejoin-marker \"printer-drill: CLIENT leaving\"); after "
    "its rejoined ready its mirror reads the host's reveal within 5 cm five samples on. It MUTATES the world (a printer, a "
    "printed object).")
CFG_FLAG(printer_job_off, "printer_job_off", "dev", false, "VOTVCOOP_PRINTER_JOB_OFF",
    "Developer red arm of the printer drill (host): never set. The host's print is recorded and sampled but no PrinterJob is "
    "sent, so the client holds no mirror at the host's first sample and host-print must say FAIL.")
CFG_FLAG(printer_job_join_off, "printer_job_join_off", "dev", false, "VOTVCOOP_PRINTER_JOB_JOIN_OFF",
    "Developer red arm of the printer drill (host): never set. A joiner is handed no running job at its world-ready, so its "
    "mirror is empty five samples on and join-mid must say FAIL.")
CFG_FLAG(prn_resolver_off, "prn_resolver_off", "dev", false, "VOTVCOOP_PRN_RESOLVER_OFF",
    "Developer red arm of the printer model drill (a guest): never set. The host's written-out file is loaded with the "
    "player's own asset folder, which holds no such model: the load builds nothing and the copy stays a box.")
CFG_FLAG(prn_hull_keep, "prn_hull_keep", "dev", false, "VOTVCOOP_PRN_HULL_KEEP",
    "Developer red arm of the printer model drill (a guest): never set. A box that turns into the model keeps its sections "
    "and collision, so the copy carries two hulls and the drill must say FAIL.")
CFG_ENUM(model_import_probe, "model_import_probe", "dev", "off", "off|on", "VOTVCOOP_MODEL_IMPORT_PROBE",
    "Developer probe (the host alone, default off; a fresh game with new_game_rules=customContent=1 and rig_asset_folder "
    "set): measures what the game's model importer does with models it writes under the mod's own folder, dev/import_probe, "
    "which the game is told is its asset folder for the length of one load. It removes what it wrote and ends on rig: VERDICT "
    "model_import_probe PASS, INVALID naming the unmeasured cases, or FAIL naming the first canon case that differs. It MUTATES the world (printed objects, then destroyed).")
