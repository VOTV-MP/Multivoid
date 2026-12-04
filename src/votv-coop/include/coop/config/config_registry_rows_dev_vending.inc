// coop/config/config_registry_rows_dev_vending.inc -- the [dev] rows of the vending machine lane's drill: the drill and its red arms.
// Included by config_registry_rows_dev_siblings.inc after the bulk rows, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(vending_grant_off, "vending_grant_off", "dev", false, "VOTVCOOP_VENDING_GRANT_OFF",
    "Developer red arm of the vending drill's coin arm (the HOST): never set. A coin that raises a machine's balance is "
    "answered with no grant, so the asker's coin stays in hand and the drill must say FAIL (the coin stayed in hand).")
CFG_FLAG(vending_buystate_off, "vending_buystate_off", "dev", false, "VOTVCOOP_VENDING_BUYSTATE_OFF",
    "Developer red arm of the vending drill's buy arm (the HOST): never set. A change of a machine's balance or stock is "
    "told to no client, so the buyer's copy keeps its old stock and the drill must say FAIL (the buy's state never came).")
CFG_FLAG(vending_keep_off, "vending_keep_off", "dev", false, "VOTVCOOP_VENDING_KEEP_OFF",
    "Developer red arm of the vending drill's refused-coin arm (the CLIENT): never set. A coin put in is destroyed at the ask, "
    "as before the grant, so a coin the host refuses is lost and the drill must say FAIL (a refused coin was lost).")
CFG_FLAG(vending_record_gate_off, "vending_record_gate_off", "dev", false, "VOTVCOOP_VENDING_RECORD_GATE_OFF",
    "Developer red arm of the vending drill's recordgate arm (the HOST): never set. A client's own save record of a vending "
    "machine is let through the record gate, so its forged balance lands on the host's machine and the drill must say FAIL "
    "(the forged balance landed on the host).")
CFG_ENUM(vending_drill, "vending_drill", "dev", "off", "off|coin|buy|join|refused|recordgate", "VOTVCOOP_VENDING_DRILL",
    "Drill (BOTH peers, the same value; one client, a fresh host world): a vending machine's coins, buys and stock are the "
    "host's. The host spawns a prop_vending_C two metres ahead, powers it through its cordPlugged, writes one item's stock "
    "and price and spawns a pmoney_c_1 coin beside it; the client's director walks it to the coin, its hand slot takes the "
    "coin (hold slot and updateHold) and uses it on the machine's mirror. coin: the client says rig: VERDICT vending PASS "
    "when the host's grant is applied (the asked coin destroyed, the copy's balance the grant's), FAIL (the coin stayed in "
    "hand) when the host says it withheld the grant. buy: after the coin the client buys the item; PASS when the host's "
    "state of the buy is applied and stock and balance each fell by one buy, FAIL (the buy's state never came) when the "
    "host says it told none. refused: the hand holds pmoney_c_16, a name the machine does not know, the host refuses it and "
    "says why, and the client says PASS when the refusal is applied for that reason with the coin in hand and the balance "
    "unchanged, FAIL (a refused coin was lost) when it is gone. join (run it with the rig's rejoin; no red, the mechanism is "
    "the prop record lane's): life 1 names the nearest PLACED machine (one the level holds) and logs [VENDING-DRILL] client "
    "join life 1 DONE; in life 2 the host changes that machine through its own verb after the joiner's world is cut and "
    "before it is world-ready, and the joiner says PASS when its copy shows the change at its bind, INVALID when its save "
    "already carried it. recordgate: the client forges a record of its copy of the machine with a balance of 999 and sends "
    "it; the host says PASS when its record gate refuses it and its balance stays, FAIL (the forged balance landed on the "
    "host) when it lands. A fixture the run does not measure says INVALID with its reason. Reds: vending_grant_off (coin), "
    "vending_buystate_off (buy) and vending_record_gate_off (recordgate) on the host, vending_keep_off (refused) on the "
    "client.")
