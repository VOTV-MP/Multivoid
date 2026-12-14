// coop/config/config_registry_rows_dev_arir.inc -- the [dev] rows of the hunting Ariral's grab and a creature's montages: the
// arir drill and its red arms. Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion
// of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(arir_take_off, "arir_take_off", "dev", false, "VOTVCOOP_ARIR_TAKE_OFF",
    "Developer red arm of the arir drill (the HOST): never set. The hunting Ariral is lent no puppet's hand, so it punches a "
    "client holding food, the punch is turned into the feed and the slap's run follows: the drill must say FAIL (the follower "
    "punched slot 1's puppet while it held a food).")
CFG_FLAG(arir_copy_off, "arir_copy_off", "dev", false, "VOTVCOOP_ARIR_COPY_OFF",
    "Developer red arm of the arir drill (the CLIENT): never set. A follower copy's pickup, forceDrop and hit on this client's "
    "player run as the game wrote them, so the copy takes the client's food or hits the client on its own: the drill must "
    "say FAIL (slot 1's follower copy took its food or hit it on its own).")
CFG_FLAG(npc_montage_off, "npc_montage_off", "dev", false, "VOTVCOOP_NPC_MONTAGE_OFF",
    "Developer red arm of the arir drill (the HOST): never set. The host reads each montage a creature starts and sends none, "
    "so a client's copy shows only its own: the drill must say FAIL (the follower's montage did not play on slot 1's copy).")
CFG_FLAG(npc_montage_copy_off, "npc_montage_copy_off", "dev", false, "VOTVCOOP_NPC_MONTAGE_COPY_OFF",
    "Developer red arm of the arir drill (the CLIENT): never set. A montage a creature copy's own graph starts plays here "
    "instead of being refused: the drill must say FAIL (a creature copy on slot 1 played a montage of its own).")
CFG_ENUM(arir_drill, "arir_drill", "dev", "off", "off|take", "VOTVCOOP_ARIR_DRILL",
    "Drill (EVERY peer, the same value; the rig save, slot 1 the actor): the hunting Ariral's grab at a client's food is the "
    "host's, as in single player. take: the director walks slot 1 to the act drill's pad, 29 m from the host, where it takes "
    "a shrimp pack into its hand; the host runs the arirFollower event, sets its follower down 4 m past slot 1's puppet and has it "
    "follow that puppet. 'rig: VERDICT arir PASS' on the host when the follower took the food by its take branch, slot 1's hand "
    "was emptied by the host's word, the montage the follower started after it played on slot 1's copy, and the host's "
    "slap of the emptied hand landed with the copy's own hit refused; FAIL at the red's event (arir_take_off, "
    "arir_copy_off, npc_montage_off, npc_montage_copy_off); a bound passing says INVALID.")
