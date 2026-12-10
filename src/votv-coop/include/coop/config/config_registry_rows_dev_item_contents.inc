// coop/config/config_registry_rows_dev_item_contents.inc -- the [dev] rows of the item-contents drill: its red arm. Included by
// config_registry_rows.inc after the seams drill's rows. The entry forms are config_registry_rows.inc's.

CFG_ENUM(item_contents_red, "item_contents_red", "dev", "off",
    "off|trust|field_keep_off|claim_overrides|amend_off|keep_at_drop|squat_off|hold_off|seed_unbounded|handkey_trust|release_early|pin_off",
    "VOTVCOOP_ITEM_CONTENTS_RED",
    "Developer red arm of the item-contents drill (HOST): never set. Each token turns one rule of the host's count of a player's "
    "items off and nothing else, and the drill arm that tests the rule must say FAIL: trust the fuel judges pay what the client "
    "reported, field_keep_off a counted class's content is no longer the host's in a client's non-drop record (no field claim), "
    "claim_overrides a blob's claim replaces an entry that stands, amend_off the profile store's rewrite to the host's numbers is "
    "off, keep_at_drop a dropped item's entry outlives its drop and a take keeps the entry that stands, squat_off a blob naming a "
    "key live in the host's world seeds it, hold_off a pour whose count has not arrived is refused instead of held, "
    "seed_unbounded a claim past its class's maximum stands, handkey_trust the key a hand record named is taken as the held "
    "item's with no entry, release_early a dropped item's entry ends at its birth, before its record is judged, pin_off the "
    "dropper's record is held to a ceiling again (the entry's number, refused only above, a lower record stands).")
CFG_ENUM(item_contents_drill, "item_contents_drill", "dev", "off",
    "off|held|amend|join|carried|forgekey|handover|dropforge|dropstale|squat|firstjoin|refile|firstpour", "VOTVCOOP_ITEM_CONTENTS_DRILL",
    "Drill, what the host counts of the items a client owns against what the client says; set on BOTH peers, with "
    "VOTVCOOP_CAN_DIR on both and a fresh host world (it MUTATES it). held, amend and join run the legs before them: held: the "
    "host spawns a generator and a plain can of 10, the client takes the can by the game's own Hold, forges it to 100 and "
    "pours; the generator must rise by 10 and the count read 0. amend: the client forges again, sends its profile and leaves "
    "(the rig's --rejoin, VOTVCOOP_ITEM_CONTENTS_DRILL_REJOIN=1 in the second life); the stored profile must read the host's "
    "number and an unchanged blob must rewrite byte for byte. join: the rejoined client forges and sends once more; the count "
    "must stand. The rest are one scenario each. carried: the client carries a big can by the grab and pours it, the host's "
    "copy must fall by the gain, and a forged record of it, which the gate lets through to the field keep, leaves the copy where it stood. forgekey: the client's hand record names a made-up "
    "key and the pour is paid nothing. handover: the client drops a can, the host sets its copy to 3, the client takes it "
    "again and the count must read 3. dropforge: the client forges its can to 100 and drops it, and the host's copy keeps "
    "10. dropstale: the client forges its can to 2, below the 10 the host counts, and drops it; the host refuses the drop's record "
    "and its copy keeps 10. squat: the client's profile names a live world can and seeds nothing, then its take counts the host's copy. "
    "firstjoin: a profile claiming a big can of 50000 is counted at the class maximum, 10000. refile: the client forges its "
    "held can to 100, puts it away (simulateDrop, the game's held-item put-away), takes it out by the player container's getObject and holds it again; "
    "the can's key must be the same, and its pour is then paid 10. firstpour: the client writes a can of 10 with a key the host never saw into its hold and "
    "pours at once, before its profile; the pour waits for the profile that claims the key and is paid 10 (INVALID when the profile came first). "
    "'rig: VERDICT item-contents PASS|FAIL|INVALID', decided at the host's own event (the judge's pour, the gate's answer, the "
    "profile's arrival, the store's Get); a bound passing says INVALID. Reds (item_contents_red): trust (held), amend_off "
    "(amend), claim_overrides (join), handkey_trust (forgekey), keep_at_drop (handover), release_early "
    "(dropforge), pin_off (dropstale), squat_off (squat), seed_unbounded (firstjoin), hold_off (firstpour).")
