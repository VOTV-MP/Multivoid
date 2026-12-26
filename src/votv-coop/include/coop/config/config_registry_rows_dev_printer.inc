// coop/config/config_registry_rows_dev_printer.inc -- the [dev] rows of the 3D printer lane: the model seam of a shared-library
// rig, the printer drill, the printer model drill and their red arms. Included by config_registry_rows_dev_siblings.inc after the roach rows. The entry forms are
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
    "and collision, so the copy carries one hull more than the host's and the drill must say FAIL.")
CFG_FLAG(prn_screen_keep, "prn_screen_keep", "dev", false, "VOTVCOOP_PRN_SCREEN_KEEP",
    "Developer red arm of the printer model drill's off arm (the HOST): never set. After a guest's ask the printer screen is "
    "left on the printer the ask printed on, not put back on the one it looked at, and the drill must say FAIL.")
CFG_FLAG(prn_hold_share, "prn_hold_share", "dev", false, "VOTVCOOP_PRN_HOLD_SHARE",
    "Developer red arm of the printer model drill's late arm (BOTH peers): never set. A printed object is outside the "
    "one-holder rule, so of two hands that take it at one instant neither keeps it and the drill must say FAIL.")
CFG_FLAG(prn_letgo_noquery, "prn_letgo_noquery", "dev", false, "VOTVCOOP_PRN_LETGO_NOQUERY",
    "Developer red arm of the printer model drill's late arm (BOTH peers): never set. A printed object another player let go "
    "of keeps no query collision here, as a trash clump's copy, so no hand can take it and the drill must say FAIL.")
CFG_FLAG(prn_leave_consumes, "prn_leave_consumes", "dev", false, "VOTVCOOP_PRN_LEAVE_CONSUMES",
    "Developer red arm of the printer model drill's late arm (the HOST): never set. A printed object in a guest's hand is destroyed as "
    "the guest leaves, as a trash clump's copy, and the drill must say FAIL.")
CFG_ENUM(printer_model_drill, "printer_model_drill", "dev", "none", "none|print|join|off|bad|late", "VOTVCOOP_PRINTER_MODEL_DRILL",
    "Drill (BOTH peers, default none; run with mp.py smoke --host-fresh, new_game_rules=customContent=1, each peer its own "
    "rig_asset_folder, the guest's holding no model; ends on rig: VERDICT printer-model-drill PASS, FAIL or INVALID): the host's "
    "3D printer models cross to a guest and are judged by what the engine holds. print (content.custom=ask; with --rejoin, "
    "--rejoin-marker \"printer-model-drill: CLIENT leaving\", --rejoin-env VOTVCOOP_PRINTER_MODEL_DRILL_LIFE=2): a box, the "
    "model while it prints, the product a model; then files landing on a box in the hand and on a flying one; then the same "
    "guest again with no byte asked. join (ask): the offer lists pictures and models, models yes, pictures no, the running "
    "job's printer shows its model, and a reopened window's Download changes nothing. off (content.custom=all): off shows boxes, all shows models, an edited lamp prints a "
    "second lamp, by an ask that leaves the host's screen on the printer it looked at. bad (content.custom=all, prn_forge=1 on the host): six forged files are each refused by their rule. "
    "late (ask; reds content_late_row on the guest, prn_hold_share and prn_letgo_noquery on both, prn_leave_consumes on the host): a guest who joined a host "
    "with no model gets a hint row and no window for a model printed later, one row for two at once, none after a No, and one printed object goes from hand to hand "
    "with one holder at a time, two grabs at one instant included, and stays when the guest who holds it is put out of the game. The drill "
    "writes its models (pmd<process id>...) into the host's rig folder and removes them.")
CFG_INT(printer_model_drill_life, "printer_model_drill_life", "dev", 1, 1, 2, "VOTVCOOP_PRINTER_MODEL_DRILL_LIFE",
    "Which life of the printer_model_drill print arm this CLIENT is in: 1 the first join, 2 the one after it was killed and "
    "came back. The rig sets it with --rejoin-env.")
CFG_FLAG(prn_answers_joined, "prn_answers_joined", "dev", false, "VOTVCOOP_PRN_ANSWERS_JOINED",
    "Developer red arm of the printer model drill's join arm (a guest): never set. Every offered kind takes the pressed "
    "button's one answer, so pictures the player unticked are downloaded and the drill must say FAIL.")
CFG_FLAG(prn_forge, "prn_forge", "dev", false, "VOTVCOOP_PRN_FORGE",
    "Developer forge of the printer model drill's bad arm (the HOST): never set. The file of a model whose folder name ends "
    "bad1..bad6 is replaced by one that breaks one rule of the model file, which a guest must refuse.")
CFG_ENUM(model_import_probe, "model_import_probe", "dev", "off", "off|on", "VOTVCOOP_MODEL_IMPORT_PROBE",
    "Developer probe (the host alone, default off; a fresh game with new_game_rules=customContent=1 and rig_asset_folder "
    "set): measures what the game's model importer does with models it writes under the mod's own folder, dev/import_probe, "
    "which the game is told is its asset folder for the length of one load. It removes what it wrote and ends on rig: VERDICT "
    "model_import_probe PASS, INVALID naming the unmeasured cases, or FAIL naming the first canon case that differs. It MUTATES the world (printed objects, then destroyed).")
