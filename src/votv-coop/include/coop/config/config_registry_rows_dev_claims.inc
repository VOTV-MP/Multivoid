// coop/config/config_registry_rows_dev_claims.inc -- the [dev] rows of the claims base's drill (coop/dev/claims_drill): the drill,
// the host's end trigger, the client's ignore of an end request and the red arms. Included by config_registry_rows_dev_siblings.inc
// after the vending rows, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(claims_drill, "claims_drill", "dev", "off", "off|lane|end|bound|refuse|classes|flood", "VOTVCOOP_CLAIMS_DRILL",
    "Drill (BOTH peers, the same value; one client): the claims base, each leg ending on the claim table's own change and said "
    "as 'rig: VERDICT claims PASS|FAIL|INVALID -- <why>'; a bound says only INVALID. lane: the client opens the laptop, its lane "
    "'drill' joins the claim and the screen closes; the host's table must still name the client until the lane drops at the host's "
    "word. end (host row claims_end_now=laptop): the host asks the holder to end and the lane answers before the bound. bound "
    "(client claims_ignore_end=1, host claims_end_now=laptop): the host ends the claim after the bound and the client loses it. "
    "refuse: a key of no class is refused. classes: a class of one row refuses a second key; a class with an age cap asks its holder "
    "to end at the age, and with claims_ignore_end=1 on the client the bound ends it and the re-claim within the cooldown is "
    "refused. flood: 50 claims in one tick are held to the budget's burst, then 20 spaced claims meet the 16-row cap. Reds: "
    "claims_lane_off (client), claims_ignore_end on the client in the end leg, claims_bound_off, claims_refuse_off, "
    "claims_bucket_off, claims_rowcap_off, claims_cooldown_off (host).")
CFG_STRING(claims_end_now, "claims_end_now", "dev", "", "VOTVCOOP_CLAIMS_END_NOW", false,
    "Developer trigger of the claims drill (the HOST): the claim key the host asks its holder to end as soon as a client holds it "
    "(the end and bound legs name 'laptop'). Empty: none.")
CFG_FLAG(claims_ignore_end, "claims_ignore_end", "dev", false, "VOTVCOOP_CLAIMS_IGNORE_END",
    "Developer option of the claims drill (the CLIENT): never set in play. The host's end request is ignored, so the host's bound "
    "has to end the claim. The bound leg and the classes leg's cooldown part set it; in the end leg it is the red arm (the host "
    "ends the claim, and the leg says FAIL).")
CFG_FLAG(claims_lane_off, "claims_lane_off", "dev", false, "VOTVCOOP_CLAIMS_LANE_OFF",
    "Developer red arm of the claims drill's lane leg (the CLIENT): never set. A lane's driver does not hold a claim, so the claim "
    "is released with the screen and the client says FAIL on the release it hears for a key its lane still holds.")
CFG_FLAG(claims_bound_off, "claims_bound_off", "dev", false, "VOTVCOOP_CLAIMS_BOUND_OFF",
    "Developer red arm of the claims drill's bound leg (the HOST): never set. The bound's scheduled end runs and does not end the "
    "row, and the leg says FAIL (the row outlived its end request's bound).")
CFG_FLAG(claims_refuse_off, "claims_refuse_off", "dev", false, "VOTVCOOP_CLAIMS_REFUSE_OFF",
    "Developer red arm of the claims drill's refuse leg (the HOST): never set. A key that matches no class is granted, and the leg "
    "says FAIL.")
CFG_FLAG(claims_bucket_off, "claims_bucket_off", "dev", false, "VOTVCOOP_CLAIMS_BUCKET_OFF",
    "Developer red arm of the claims drill's flood leg (the HOST): never set. A peer's claims are not held to the budget, and the "
    "leg says FAIL on the flood line that grants more than the burst.")
CFG_FLAG(claims_rowcap_off, "claims_rowcap_off", "dev", false, "VOTVCOOP_CLAIMS_ROWCAP_OFF",
    "Developer red arm of the claims drill's flood leg (the HOST): never set. A peer may hold more than 16 rows, and the leg says "
    "FAIL on the 17th granted.")
CFG_FLAG(claims_cooldown_off, "claims_cooldown_off", "dev", false, "VOTVCOOP_CLAIMS_COOLDOWN_OFF",
    "Developer red arm of the claims drill's classes leg (the HOST): never set. A peer whose claim the host ended may claim the "
    "key again within the cooldown, and the leg says FAIL on the grant.")
