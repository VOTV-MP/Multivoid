// coop/config/config_registry_rows_dev_pyramid.inc -- the [dev] rows of the walking pyramid's lane: its drill and its three red
// arms. Included by config_registry_rows_dev_siblings.inc after the world-kind row. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(pyramid_drill, "pyramid_drill", "dev", "off", "off|gather", "VOTVCOOP_PYRAMID_DRILL",
    "Drill (BOTH peers, default off; run with mp.py smoke on a fresh story host world; the first run also exports "
    "VOTVCOOP_FINGERPRINT_CAPTURE=1 for the new rows), ending on rig: VERDICT pyrdrill-host and pyrdrill-client PASS, FAIL or "
    "INVALID: the walking pyramid's brain is the host's and its gather reaches the client. gather: once the client's watches "
    "stand the host forces the night and the pyramid event and rings every live killerwisp 150 m around the pyramid whenever its "
    "seeWisps picks none; when the wisp's gather runs on the host it says so, and the client PASSes when the game's own gather "
    "commit ran on its mirror from the host's word (the mirror gathering now and on a later tick, not walking, the wisp mirror "
    "gathered, the montage's begin notify seen), the lane refused some brain body and none of the four ran on the client. The "
    "host prints its line after the client's word.")
CFG_FLAG(pyramid_brain_gate_off, "pyramid_brain_gate_off", "dev", false, "VOTVCOOP_PYRAMID_BRAIN_GATE_OFF",
    "Developer red arm of the pyramid drill (client): never set. The pyramid's four brain bodies are not watched at the script "
    "gate on this peer, so its mirror's own brain runs and the drill must say FAIL at the first body that runs.")
CFG_FLAG(pyramid_gather_relay_off,"pyramid_gather_relay_off", "dev", false, "VOTVCOOP_PYRAMID_GATHER_RELAY_OFF",
    "Developer red arm of the pyramid drill (host): never set. The host's watch on the wisp's gather sends no PyramidGather, so "
    "the client must say FAIL at the host's word that the gather ran: the gather never reached it.")
CFG_FLAG(pyramid_gather_commit_off, "pyramid_gather_commit_off", "dev", false, "VOTVCOOP_PYRAMID_GATHER_COMMIT_OFF",
    "Developer red arm of the pyramid drill (client): never set. A PyramidGather is received and counted but the entry into the "
    "pyramid mirror's graph is skipped, so the drill must say FAIL: the host's gather arrived and the mirror never gathered.")
