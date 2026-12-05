// coop/config/config_registry_rows_dev_laid.inc -- the [dev] rows of the laid pieces drill (coop/dev/building_laid_drill): its arms
// and its red. Included by config_registry_rows_dev_siblings.inc after the switch rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(building_laid_drill, "building_laid_drill", "dev", "off", "off|rug|sticker|candle|faucet|lights|gone|join",
    "VOTVCOOP_BUILDING_LAID_DRILL",
    "Drill (BOTH peers, the same value; one client): a rug, sticker, candle, faucet or string of lights is the host's building "
    "piece on every peer. rug, sticker, candle, faucet, lights: once the client's join is over, the host makes the piece in "
    "front of its player (a string of lights laid by its own load from a record of three points) and names it by its building "
    "element id; at that word, which follows the lane's ops, the client says PASS when its copy is bound to the id as the host's "
    "class (a string of lights with the host's point count), FAIL when no copy and no op of it is here or it differs. gone: the "
    "host makes a rug, the client says it holds the copy, the host destroys its rug, and the client says PASS when its copy is "
    "gone at the host's word, FAIL when it stands. join: the host makes a rug, a sticker, a candle and a faucet before the client "
    "joins; the joiner judges each as above. 'rig: VERDICT building-laid PASS|FAIL|INVALID'; a bound passing says INVALID. Red: "
    "building_laid_family_off on the host.")
CFG_FLAG(building_laid_family_off, "building_laid_family_off", "dev", false, "VOTVCOOP_BUILDING_LAID_FAMILY_OFF",
    "Developer red arm of the laid pieces drill (the HOST): never set. A laid piece's birth (rug_C, rug_c_C, sticker_C, "
    "xmaslight_C, faucet_C, candle_C) and its join op are not sent, so no client holds a copy and the drill must say FAIL.")
