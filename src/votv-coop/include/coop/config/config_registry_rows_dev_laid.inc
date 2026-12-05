// coop/config/config_registry_rows_dev_laid.inc -- the [dev] rows of the laid pieces drill (coop/dev/building_laid_drill): its arms
// and its red. Included by config_registry_rows_dev_siblings.inc after the switch rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(building_laid_drill, "building_laid_drill", "dev", "off", "off|rug|sticker|candle|faucet|lights|gone|join|put|put_candle|take|take_candle|refused|forged|put_lights",
    "VOTVCOOP_BUILDING_LAID_DRILL",
    "Drill (BOTH peers, the same value; one client): a rug, sticker, candle, faucet or string of lights is the host's building "
    "piece on every peer. rug, sticker, candle, faucet, lights: once the client's join is over, the host makes the piece in "
    "front of its player (a string of lights laid by its own load from a record of three points) and names it by its building "
    "element id; at that word, which follows the lane's ops, the client says PASS when its copy is bound to the id as the host's "
    "class (a string of lights with the host's point count), FAIL when no copy and no op of it is here or it differs. gone: the "
    "host makes a rug, the client says it holds the copy, the host destroys its rug, and the client says PASS when its copy is "
    "gone at the host's word, FAIL when it stands. join: the host makes a rug, a sticker, a candle and a faucet before the client "
    "joins; the joiner judges each as above. put, put_candle: the client lays a held rug (placeFromHand) or candle (its LMB) on "
    "the floor ahead; the put is asked of the host, granted, run on the client and laid on the host from its record; the host "
    "says FAIL when no ask came before the client's word or the granted put was not laid, the client PASS when its item is spent "
    "and the host's piece is bound here. take, take_candle: the client takes up the host's rug or candle by its action; the host "
    "says FAIL when the granted take did not end its piece, the client PASS when its copy is gone at the host's word. refused: the "
    "client's put names a place 20 m away; the client says PASS when the host refused it and its held rug is still whole, FAIL when "
    "it was spent. put_lights: the client takes a spool into its hand by the game's pickup, clicks two lights and finishes the string; "
    "each click and the finish are asked, granted and run, and the host lays and finishes its own string; the host says FAIL when "
    "it laid no string, the client PASS when the host's string is bound here with the host's point count. forged: the client sends a done no grant names; the host says PASS when it was refused and nothing was laid. "
    "'rig: VERDICT building-laid PASS|FAIL|INVALID'; a bound passing says INVALID. Reds: building_laid_family_off (rug..join), "
    "building_laid_commit_off (put, take, put_lights), building_laid_reach_off (refused), building_laid_grant_off (forged) on the host, "
    "building_laid_ask_off (put) on the client.")
CFG_FLAG(building_laid_family_off, "building_laid_family_off", "dev", false, "VOTVCOOP_BUILDING_LAID_FAMILY_OFF",
    "Developer red arm of the laid pieces drill (the HOST): never set. A laid piece's birth (rug_C, rug_c_C, sticker_C, "
    "xmaslight_C, faucet_C, candle_C) and its join op are not sent, so no client holds a copy and the drill must say FAIL.")
CFG_FLAG(building_laid_ask_off, "building_laid_ask_off", "dev", false, "VOTVCOOP_BUILDING_LAID_ASK_OFF",
    "Developer red arm of the laid pieces drill's put arm (the CLIENT): never set. A client's put or take runs on its own copy "
    "and asks nothing of the host, so the host lays nothing and the drill must say FAIL.")
CFG_FLAG(building_laid_commit_off, "building_laid_commit_off", "dev", false, "VOTVCOOP_BUILDING_LAID_COMMIT_OFF",
    "Developer red arm of the laid pieces drill's put and take arms (the HOST): never set. A granted done lays or ends nothing "
    "on the host, so the drill must say FAIL.")
CFG_FLAG(building_laid_reach_off, "building_laid_reach_off", "dev", false, "VOTVCOOP_BUILDING_LAID_REACH_OFF",
    "Developer red arm of the laid pieces drill's refused arm (the HOST): never set. The sender's reach is not measured, so a put "
    "20 m away is granted, the client's item is spent and the drill must say FAIL.")
CFG_FLAG(building_laid_grant_off, "building_laid_grant_off", "dev", false, "VOTVCOOP_BUILDING_LAID_GRANT_OFF",
    "Developer red arm of the laid pieces drill's forged arm (the HOST): never set. A done is laid without a grant to match, so "
    "a forged done lays a piece and the drill must say FAIL.")
