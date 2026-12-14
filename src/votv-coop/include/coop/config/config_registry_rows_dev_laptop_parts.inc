// coop/config/config_registry_rows_dev_laptop_parts.inc -- the [dev] rows of the base PC parts' drill: the drill and its
// red arms. Included by config_registry_rows_dev_siblings.inc after the vending rows, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(laptop_cable_bind_off, "laptop_cable_bind_off", "dev", false, "VOTVCOOP_LAPTOP_CABLE_BIND_OFF",
    "Developer red arm of the laptop part drill's cable arms (the HOST): never set. The base PC's cables keep the "
    "endpoints the Blueprint names, which have no rigid body, so a pulled part passes its cable and the drill must say "
    "FAIL (beyond the cable limit).")
CFG_FLAG(laptop_part_hold_off, "laptop_part_hold_off", "dev", false, "VOTVCOOP_LAPTOP_PART_HOLD_OFF",
    "Developer red arm of the laptop part drill's client arms (the CLIENT): never set. The parts' lane is off, so the "
    "client's own copy is picked up and the drill must say FAIL (the client picked up its local copy).")
CFG_FLAG(laptop_parts_pickup_stream_off, "laptop_parts_pickup_stream_off", "dev", false,
    "VOTVCOOP_LAPTOP_PARTS_PICKUP_STREAM_OFF",
    "Developer red arm of the laptop part drill's host arms (the HOST): never set. The host's own pickupObject of a part "
    "starts no pose stream, so the client never sees the part held and the drill must say FAIL (the observer did not see "
    "the part held and moved).")
CFG_FLAG(laptop_parts_hold_stream_off, "laptop_parts_hold_stream_off", "dev", false,
    "VOTVCOOP_LAPTOP_PARTS_HOLD_STREAM_OFF",
    "Developer red arm of the laptop part drill's client arms (the HOST): never set. A client's granted hold starts no "
    "pose stream, so its copy never shows the part held and the drill must say FAIL (the hold never streamed here).")
CFG_FLAG(laptop_parts_settle_off, "laptop_parts_settle_off", "dev", false, "VOTVCOOP_LAPTOP_PARTS_SETTLE_OFF",
    "Developer red arm of the laptop part drill's throw arms (the HOST): never set. The pose stream ends with the last "
    "hold, before a thrown part lands, so the client's copy stays where it left the hand and the drill must say FAIL "
    "(the client's copy is not the host's resting layout).")
CFG_FLAG(laptop_parts_join_off, "laptop_parts_join_off", "dev", false, "VOTVCOOP_LAPTOP_PARTS_JOIN_OFF",
    "Developer red arm of the laptop part drill's join arm (the HOST): never set. A joiner's world-ready edge sends it "
    "no layout, so its copies keep the save's places and the drill must say FAIL (no layout reached the joiner).")
CFG_FLAG(laptop_parts_park_off, "laptop_parts_park_off", "dev", false, "VOTVCOOP_LAPTOP_PARTS_PARK_OFF",
    "Developer red arm of the laptop part drill's park arm (the CLIENT): never set. A Blueprint's SetSimulatePhysics on "
    "a parked copy is let through, so the copy simulates and the drill must say FAIL (a parked copy was set simulating).")
CFG_STRING(laptop_part_drill, "laptop_part_drill", "dev", "", "VOTVCOOP_LAPTOP_PART_DRILL", false,
    "Drill (the host and client 1, the same value; client 2 too for join): the base PC's parts are the host's. One peer "
    "walks to the PC with the director, grabs a part with its own use press, carries it and lets go while the other "
    "observes; after each leg the host sends its resting layout behind the lane's last layout and the client judges its "
    "copies against it. host/client: all five parts; host-<part>/client-<part> (case-carry, keyboard, mouse, zip-carry, "
    "speaker): one; host-case/client-case, host-zip/client-zip: one cable pulled to its limit; host-throw/client-throw: "
    "the fire press throws the mouse. join: client 2 joins after the host knocked the mouse aside; it judges its copies "
    "at the host's marker behind its join layout. park: client 1 calls SetSimulatePhysics(true) on its parked mouse as a "
    "Blueprint would; PASS when the copy stays parked. far: client 1, out of reach, sends a grab of every part; PASS when "
    "the host refuses all five. Reds: laptop_part_hold_off (client), laptop_cable_bind_off, "
    "laptop_parts_pickup_stream_off, laptop_parts_hold_stream_off, laptop_parts_settle_off, laptop_parts_join_off (host) "
    "and laptop_parts_park_off (client).")
