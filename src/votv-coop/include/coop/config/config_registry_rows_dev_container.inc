// coop/config/config_registry_rows_dev_container.inc -- the [dev] container rows that sat together in the dev row list,
// moved in their order: the contents selftest, the join drill with its two red arms, the opener probe and the
// view drill, the writer probe, and the drone sack drill with its prop row and its two red arms. Included by
// config_registry_rows_dev.inc where the container rows stood, so each of them keeps its place in every expansion of
// the list; the drone sack drill's own row came here from further down, and its place in the census listing moved
// with it. The entry forms are config_registry_rows.inc's.

CFG_FLAG(container_selftest, "container_selftest", "dev", false, "VOTVCOOP_CONTAINER_SELFTEST",
    "Autonomous selftest: container contents sync. It MUTATES the world -- it extracts an item on"
    " each peer -- so it is armed per run from the environment, like the hand-drop one.")
CFG_FLAG(container_join_drill, "container_join_drill", "dev", false, "VOTVCOOP_CONTAINER_JOIN_DRILL",
    "Drill (BOTH peers): the host extracts an item while a joiner is connected but not world-ready; the joiner "
    "then reports a content hash per world container and the host judges it. Lines tagged [CONTAINER-JOIN] and "
    "[CONTAINER-PARITY]; the host's DONE line ends it. It MUTATES the world.")
CFG_FLAG(container_retry_red, "container_retry_red", "dev", false, "VOTVCOOP_CONTAINER_RETRY_RED",
    "Red arm for the container join drill: a container send refused with no world-ready peer is re-armed "
    "every sweep, as before the fix, and counted.")
CFG_FLAG(drone_sale_watch_off, "drone_sale_watch_off", "dev", false, "VOTVCOOP_DRONE_SALE_WATCH_OFF",
    "Red arm for the drone sack drill (HOST): the watch that publishes the drone's emptied container after a sale "
    "is not registered, so the clients' copies keep the sold items until something else writes the container.")
CFG_FLAG(container_writer_probe, "container_writer_probe", "dev", false, "VOTVCOOP_CONTAINER_WRITER_PROBE",
    "Probe (HOST): every 2 s reads each world container's content hash and says once per container when it "
    "changed with no write the container lane saw (a local write, an applied remote slice or a connect seed's "
    "send), naming a writer nothing watches. On a CLIENT it says once per (container, outermost script function) "
    "when an addObject or takeObj ran on a shared container's mirror outside an asked act. Read-only. Lines "
    "tagged container_writer_probe.")
CFG_FLAG(container_parity_red, "container_parity_red", "dev", false, "VOTVCOOP_CONTAINER_PARITY_RED",
    "Red arm for the container parity report (the CLIENT): flips one bit of the first row's content hash "
    "before sending, so the host's judge must report a mismatch.")
CFG_FLAG(container_opener_probe, "container_opener_probe", "dev", false, "VOTVCOOP_CONTAINER_OPENER_PROBE",
    "Probe (host): once each client's world is up and it has a body, every drone, dronesack and ATV with "
    "the container it opens, the lookups both ways that must name the pair, and each client's reach to "
    "both, again when a client stands at an opener; a verdict per pass. Read-only.")
CFG_FLAG(container_view_drill, "container_view_drill", "dev", false, "VOTVCOOP_CONTAINER_VIEW_DRILL",
    "Drill (client): walks to the ATV, opens its container through the game's own openPropInv, then walks "
    "back; the view must stay open while the ATV is within reach and close on the tick it leaves it. Run it "
    "with join_at_host=1. Lines tagged [CVIEW-DRILL]; the client's DONE line, carrying the verdict, ends it.")
CFG_ENUM(join_prop_loss_drill, "join_prop_loss_drill", "dev", "off", "off|break|swing|heldbreak|fire|rekey|twin|stack|late|throwat",
    "VOTVCOOP_JOIN_PROP_LOSS_DRILL",
    "Drill (BOTH peers, run with join_at_host=1): the host puts beer cans on the ground ahead of it before the client "
    "joins; the peers sequence each other by lobby-chat lines and each prints `<role> <arm> PASS|FAIL|INCONCLUSIVE`, "
    "then DONE. break -- once the join is over the client calls a resting mirror's impactDamage with no hitting actor; "
    "its copy and the host's can must stand. fire -- the same with fireDamage. swing -- the client takes the axe, walks "
    "within 150 cm of a host can's mirror and swings at it until its copy is gone or 20 swings, each aimed at the copy's place a moment before, the first after the host has a pose for it; "
    "both copies must go, the client's by its own break as the elected syncer and the host's by that destroy. "
    "heldbreak -- the client takes a host can into its hand with the director's grab and calls its impactDamage; the "
    "copy must go and the host's can with it. rekey -- two cans 13.7 cm apart: the client destroys one before the "
    "join's snapshot bracket, then after the bracket the other must still carry its own key, each key must resolve to "
    "its own actor, and the host must still hold both. twin -- the client destroys its copy of a can and spawns one "
    "of its own at its place before the bracket; after it key A must resolve to that can. stack -- three cans 13.7 cm "
    "apart on X: the client destroys the middle copy before the bracket; after it the other two must keep their own "
    "keys and the middle key must resolve to a third actor. late -- the host places a can on the client's line that "
    "its bracket closed; it must show with no wait. throwat -- a measure: the client throws a can at a host can's "
    "mirror, up to 3 times. Run all with impact_damage_probe=1 on both peers. Lines tagged [JPL-DRILL].")
CFG_FLAG(prop_damage_gate_off, "prop_damage_gate_off", "dev", false, "VOTVCOOP_PROP_DAMAGE_GATE_OFF",
    "Developer red arm: never set. The client's gate on a prop's impactDamage and fireDamage does nothing, so a client's "
    "own physics can break a mirror of a host prop again and the join prop loss drill's break and fire arms must fail.")
CFG_FLAG(prop_damage_gate_strict, "prop_damage_gate_strict", "dev", false, "VOTVCOOP_PROP_DAMAGE_GATE_STRICT",
    "Developer red arm: never set. The client's gate on a prop's impactDamage and fireDamage ignores that this client "
    "holds, threw or syncs the prop, so a prop it holds no longer breaks on its own count and the join prop loss "
    "drill's held-break arm must fail.")
CFG_FLAG(hit_intent_refuse_prop, "hit_intent_refuse_prop", "dev", false, "VOTVCOOP_HIT_INTENT_REFUSE_PROP",
    "Developer red arm: never set (HOST). The host takes no prop as the target of a client's hit: it elects no swinger "
    "and drives its own copy of the prop instead. The client's break is never granted, so the join prop loss drill's "
    "swing arm must fail: the client's copy follows the host and both copies of the can stand.")
CFG_FLAG(bracket_position_wait_off, "bracket_position_wait_off", "dev", false, "VOTVCOOP_BRACKET_POSITION_WAIT_OFF",
    "Developer red arm: never set (CLIENT). Inside the snapshot bracket a host spawn that matches a neighbour by "
    "position binds it on arrival, as it did before the bracket's end was awaited, so the bracket's eid order decides "
    "whose actor each key gets and the join prop loss drill's rekey arm must fail.")
CFG_ENUM(container_intent_drill, "container_intent_drill", "dev", "off", "off|take|settle|abort|deadline|double|ghost|held|race|two|sale|depart|room|forge|unasked|putrecord|puthand|putfood|puthidden|putnested|putempty|puthover|putreserved|putfull|putfullhand|putdepart|putdeadline|putowed|putjoin|putshift|putzip|putlist|takes|throwhand|throwgrab|throwhostgrab|throwclamp|throwplace|throwjoin|throwdepart|throwtouch|throwinto",
    "VOTVCOOP_CONTAINER_INTENT_DRILL",
    "Drill (BOTH peers): both pick the same shared container (the smallest element id, within 5000 cm of the player, "
    "that holds two records or more and that a nav route reaches; race, two, sale and room take one whose first record "
    "is unique first; with none reached, the nearest); "
    "the client walks to it, opens it and presses its first slot, and prints the reply-to-commit time and the "
    "container and own counts; the host prints the container's count and the act holds on change. take -- the "
    "honest take. settle -- the press comes 5 s after the screen opened. abort -- the replay is parked and the "
    "screen closed under it, so the take is aborted. deadline -- the replay is parked past the host's hold "
    "deadline, so the client aborts the stale grant. double -- abort, sent twice. held -- the replay is parked "
    "20 s and still runs. ghost -- a record the host never had is pressed. race -- the client's grant, then the host's own "
    "press of the same container; the client keeps the item and the host does not. two -- two clients press the same "
    "record (run with --observer): one grant and one Gone. sale -- the host's reply is held and a raw clear of the "
    "container (a stand-in for a sale) comes between the grant and the replay; the client keeps the item. depart -- "
    "the replay is parked and the rig drops the client (--rejoin --rejoin-marker \"[CI-DRILL] client depart "
    "parked\"); the host's record returns. room -- the client's own inventory has no room, so the item stays a world "
    "prop. forge -- the client writes a record into its mirror twice, a second apart, and publishes each: the host "
    "refuses both as not a birth and sends its truth once (red: container_slice_accept_red=1 on the host). unasked -- "
    "the client calls the game's addObject on its mirror outside any act: the writer probe names it "
    "(container_writer_probe=1 on the client) and the host receives no slice. The put arms pick no container: the host spawns a target (a backpack, a minifridge for putfood) 600 cm "
    "ahead of the client and the item it takes, and each arm MEASURES and prints. putrecord -- the client pockets a "
    "drive and puts it in by the hotbar key. puthand -- it carries a drive past the target and puts it in by hold and "
    "run. putfood -- the same with food and the fridge; the held food's temperature, ripeness, record clock and hash are "
    "printed at the ask and the replay. puthidden -- a hovered slot is hidden and the take key asked: no put may be "
    "asked. putnested -- a gembox that holds a record is put into the target: refused, no put asked. putempty -- an "
    "empty gembox is put in by the hotbar key and the host's stored record is read. puthover -- a slot is hovered "
    "under the parked replay: the put is aborted and the slot's record not taken (red: container_act_no_hover_guard). "
    "putreserved -- the host's own put into the target while the client's grant stands is refused (red: "
    "container_act_no_reservation). putfull / putfullhand -- the target is filled to its volume first and the client's "
    "hotbar-key / hold-and-run put is refused for space. putdepart -- the client leaves with its grant parked "
    "(--rejoin --rejoin-marker \"[CI-DRILL] client putdepart parked\"); the host releases the reservation and inserts "
    "nothing. putdeadline -- the replay is parked past the host's 30 s deadline: the late done is inserted once, a "
    "second done of it is a bad commit, and the next put is answered Lapsed (red: container_act_no_lapse). putowed -- "
    "the host's insert answers NotReady (container_act_insert_notready=1 or 2): the put is given up after 30 tries and the "
    "client's mirror loses the phantom record; with 2 a take is then aborted and its restore must stay owed, never given "
    "up, until the knob is set to 0. putshift -- two drives are pocketed and the hotbar-key put of one is parked; the "
    "selection moves to the other drive and the replay is released: the put must land, the asked drive selected again "
    "by its record (red: container_act_no_reselect). putzip -- putrecord with a zip drive as born, whose read-writes are above "
    "a plain floppy's: the host's stored record must hold them (red: disc_bound_base). putlist -- the client pockets a plain drive and a zip drive, asks to put the zip drive, and takes "
    "the plain one out of its inventory under the parked replay: the host must hold exactly the zip drive (red: "
    "container_act_no_reselect). putjoin -- two clients (--observer): the first client's put is granted while the "
    "second joins, the second asks the same target and waits at the head, then both commit. takes -- the host fills a backpack with twelve drives and the client takes them one after another "
    "by the screen's first slot, each ask sent when the one before is answered: all twelve must be granted and none may wait "
    "for the host's budget (red: container_act_old_pace). throwhand and throwgrab "
    "(run with container_route_census=1 on both peers) MEASURE a client throwing a drive at a shared backpack from about "
    "350 cm, from the hotbar hand or from a physics grab (throwhostgrab: the host grabs and throws, the client only traces): "
    "both peers trace the flight, the first blocking hit, the overlap and the final poses, "
    "and the host prints MEASURED per throw; they fail only on a fixture failure, and on the flight: the thrower's "
    "copy parked in flight, or the host's copy more than the bound from the thrower's at the instants the client "
    "says (red: container_throw_no_elect, container_throw_no_velocity). throwclamp -- throwhand with "
    "container_throw_scale=10: the host's copy must fly no faster than the throw bound (red: container_throw_no_clamp). "
    "throwplace -- the client lets go of a grab and then places a held drive with the game's precision place: neither "
    "carries a throw sequence and the host elects no syncer. throwjoin (--observer) -- a second client joins while the "
    "client's grab throw flies: its copy follows the relayed rows. throwdepart -- the client leaves at the first "
    "admitted row (--rejoin --rejoin-marker \"[CI-DRILL] client throwdepart parked\"): the host takes the prop back at "
    "the last row's velocity and it lands where the host's copy lands. throwtouch -- the host grabs the flying prop "
    "150 ms after the first admitted row: the host overrides the syncer and the thrower's copy follows the host. The "
    "run on throwhand with container_throw_stepped_rows prints whether the host revoked the thrower's trust. "
    "throwinto (container_route_census=1 on both peers) -- the client throws a hand drive into a shared open basket from "
    "about 70 cm (n=1, up to two retries on a miss), then brings a grabbed one over a basket of its own and lets go (n=2, the control, no throw), "
    "then lowers a grabbed one into the box of another basket of its own without letting go (n=3, held), then takes the one record of an unarmed "
    "basket on the screen and throws a hand drive into it (n=4, armed by the take), then, with a second client (--observer), the first "
    "takes from an unarmed basket and the second throws into it (n=5; without a second client it is NOT MEASURED): "
    "each is judged on both peers, host +1, client mirror +1 and no live copy of the drive left (n=3: and the client's grab ended; "
    "n=5: and the first client's mirror +1). "
    "Lines tagged [CI-DRILL]; the "
    "host's DONE line ends it. It MUTATES the world.")
CFG_FLAG(container_act_no_escrow, "container_act_no_escrow", "dev", false, "VOTVCOOP_CONTAINER_ACT_NO_ESCROW",
    "Red arm for the container intent drill (HOST): a grant opens its escrow with the record found but does not "
    "remove it from the container, so a second taker finds it still there and the item is taken twice.")
CFG_FLAG(container_act_old_pace, "container_act_old_pace", "dev", false, "VOTVCOOP_CONTAINER_ACT_OLD_PACE",
    "Red arm for the container intent drill's takes arm (HOST): a sender's container acts are served at 4 at once and 2 a "
    "second, as before Ghezra/Multivoid issue 45, so a client taking item after item waits for the budget.")
CFG_FLAG(container_slice_accept_red, "container_slice_accept_red", "dev", false, "VOTVCOOP_CONTAINER_SLICE_ACCEPT_RED",
    "Red arm for the container intent drill's forge arm (HOST): a client's container slice that is not a thrown "
    "container's birth is not refused at the receive edge, so the host applies the forged record and relays it.")
CFG_FLAG(container_act_no_hover_guard, "container_act_no_hover_guard", "dev", false, "VOTVCOOP_CONTAINER_ACT_NO_HOVER_GUARD",
    "Red arm for the put drill's puthover (CLIENT): the replay of a hotbar-key put no longer checks that no slot "
    "is hovered, so a slot hovered after the ask is pressed by the replay and its record is taken unjudged.")
CFG_FLAG(container_act_no_reselect, "container_act_no_reselect", "dev", false, "VOTVCOOP_CONTAINER_ACT_NO_RESELECT",
    "Red arm for the put drill's putshift and putlist (CLIENT): the replay of a hotbar-key put does not select the asked record again, "
    "so a selection that moved aborts the put.")
CFG_FLAG(disc_bound_base, "disc_bound_base", "dev", false, "VOTVCOOP_DISC_BOUND_BASE",
    "Red arm for the put drill's putzip (HOST): a client's disc put into a container is bounded by the plain floppy's default "
    "read-writes, not by its own class's, so a zip drive is refused.")
CFG_FLAG(container_act_no_reservation, "container_act_no_reservation", "dev", false, "VOTVCOOP_CONTAINER_ACT_NO_RESERVATION",
    "Red arm for the put drill's putreserved (HOST): a put's grant opens no reservation, so the host's own put "
    "into the same container is not refused while the client's put stands granted.")
CFG_FLAG(container_act_no_lapse, "container_act_no_lapse", "dev", false, "VOTVCOOP_CONTAINER_ACT_NO_LAPSE",
    "Red arm for the put drill's putdeadline (HOST): a sender whose reservation lapsed, or was abandoned late, "
    "is never slowed, so its next put is granted at once instead of answered Lapsed.")
CFG_FLAG(container_act_no_hand_table, "container_act_no_hand_table", "dev", false, "VOTVCOOP_CONTAINER_ACT_NO_HAND_TABLE",
    "Red arm for the put drill's putfood (CLIENT): the per-class table of hold-and-run hash exclusions is empty, so "
    "only the transform and the lifespan are left out and a held food's ticking fields abort the put.")
CFG_INT(container_act_insert_notready, "container_act_insert_notready", "dev", 0, 0, 2, "VOTVCOOP_CONTAINER_ACT_INSERT_NOTREADY",
    "Drill knob for the put drill's putowed (HOST): 1 -- the insert of a put's record answers NotReady every time, so "
    "the put goes the owed path and is given up after 30 tries; an escrow's restore is not affected. 2 -- the host's "
    "restores (Source::Host) answer NotReady too, and the arm's second phase asserts a restore owed that way is never "
    "given up; the drill then sets the knob back to 0 and the record lands.")
CFG_STRING(container_route_census, "container_route_census", "dev", "", "VOTVCOOP_CONTAINER_ROUTE_CENSUS", false,
    "Census (BOTH peers): counts each container verb on a shared world container by the route on its stack (the "
    "slot press, the take key, hold+run, the overlap, the vacuum; none is the game's own logic) and the slices "
    "each route sends, every 30 s and at session end. Lines tagged [CI-CENSUS]. 1 -- the census alone. drill -- "
    "also drives each route once on the client against a container the host places beside it, and reads the "
    "open screen and the record hashes on both peers.")
CFG_FLAG(container_throw_no_elect, "container_throw_no_elect", "dev", false, "VOTVCOOP_CONTAINER_THROW_NO_ELECT",
    "Red arm for the throw arms (HOST): a thrown prop elects no syncer, so the host's own simulation of the throw "
    "is the only flight it streams and the copies part from the thrower's after the first contact.")
CFG_FLAG(container_throw_no_velocity, "container_throw_no_velocity", "dev", false, "VOTVCOOP_CONTAINER_THROW_NO_VELOCITY",
    "Red arm for the throw arms (CLIENT): the drop intent of a thrown prop sends zero velocity, so the host's copy "
    "falls where the throw began while the thrower's flies on.")
CFG_FLAG(container_throw_no_clamp, "container_throw_no_clamp", "dev", false, "VOTVCOOP_CONTAINER_THROW_NO_CLAMP",
    "Red arm for the throwclamp arm (HOST): a client's release and drop-intent velocities are not clamped to the "
    "throw bounds, so the host's copy flies at the forged speed.")
CFG_INT(container_throw_scale, "container_throw_scale", "dev", 1, 1, 100, "VOTVCOOP_CONTAINER_THROW_SCALE",
    "Dev (CLIENT): the velocity a thrown prop's drop intent and release carry is multiplied by this, a forged "
    "throw for the throwclamp arm. 1 = off.")
CFG_FLAG(container_throw_stepped_rows, "container_throw_stepped_rows", "dev", false, "VOTVCOOP_CONTAINER_THROW_STEPPED_ROWS",
    "Red arm for the throw arms (CLIENT and HOST): from its eighth drive row on, the thrower of a thrown prop offsets "
    "each row's position 1000 cm further than the last, so the host's step test fails. The host shows such a row all the same and counts it; a run "
    "of failed rows revokes the thrower's right and the host takes the prop back.")
CFG_FLAG(container_throw_join_nohold, "container_throw_join_nohold", "dev", false, "VOTVCOOP_CONTAINER_THROW_JOIN_NOHOLD",
    "Red arm for the throwjoin arm (HOST): no hold on the second client's world-ready answer, and the throw waits for "
    "its world-ready, so the joiner is seeded before the flight and the arm must fail with 'the joiner was not in flight'.")
CFG_FLAG(container_arming_measure, "container_arming_measure", "dev", false, "VOTVCOOP_CONTAINER_ARMING_MEASURE",
    "Measure round for a container's box arming (BOTH peers, with container_intent_drill=throwinto and "
    "container_route_census=1): a native post hook on UPrimitiveComponent::SetCollisionEnabled prints every call on a shared "
    "container's overlap component (the baskets, a roomba), counts every call game-wide and prints the rate every 5 s; a PRE "
    "watch on dingus logs the inline call and its caller; after the five sub-runs a tail fills a basket, the client takes from it "
    "through the opened screen (the slot's pressButton) and a basket that already holds a drive is armed. Measures only: nothing is "
    "cancelled. The host's last line is the answer line, prefixed arming.")
CFG_FLAG(container_overlap_no_cancel, "container_overlap_no_cancel", "dev", false, "VOTVCOOP_CONTAINER_OVERLAP_NO_CANCEL",
    "Red arm for the throwinto arm and the drone sack drill's arm 2 (CLIENT): the client's cancel of putObjectIn_overlap on a "
    "shared mirror, from any caller, is skipped, so the BP body runs on the client as it did before the host "
    "judged the put: the client files the prop into its mirror and destroys it, and the host's copy is not put (arm 2: it is "
    "lost with no record, rig: VERDICT dronesack-arm2 FAIL).")
CFG_INT(dronesack_drill, "dronesack_drill", "dev", 0, 0, 5, "VOTVCOOP_DRONESACK_DRILL",
    "Drill (BOTH peers, the same value): the host puts a drone sack on the floor in front of itself and the client "
    "says its mirror of it is bound. 1 -- the host drops a loot crate onto the sack; for 15 s each peer logs the "
    "crate's local destroy (and the caller's class), the client whether its destroy seam sent a PropDestroy, the "
    "host whether one reached it, and the sack's record counts. 2 -- the host spawns six loose props round the "
    "sack and the client walks to each with the director, grabs it, carries it over the sack and lets go; each "
    "peer logs the destroys it sees, the client names the props it let go of, and once each is filed, destroyed or "
    "at rest the host compares the records filed in the drone container with the props gone and says "
    "rig: VERDICT dronesack-arm2 PASS, FAIL or INVALID (fewer than three props gone is too few to judge); the run ends "
    "there (dronesack_prop=drive: zip disks instead of cups; the green and the red were run with disks); its red is "
    "container_overlap_no_cancel=1 on the client. 3 -- the host itself drops six cups and one fresh crate onto the sack, "
    "one at a time, then calls the drone; both peers take the container census around the sale and log the crate's "
    "inventory index and which containers hold it afterwards. Arms 1 and 3 judge nothing. Lines tagged [SACK-DRILL] and "
    "[SACK-CENSUS]. 4 -- arm 3, with the client walking to the sack and opening its screen before the sale; at the "
    "host's sale marker it presses the first slot, a player's take, which is an act, so the press races the sale's "
    "publication. Both peers judge it: the take is refused Gone and nothing comes out, and the sack stays at 0 on "
    "the host (a publication that came first leaves nothing to press, which also passes). The client also judges its "
    "mirror: it reads 0 within 2 s of the sale, or it fails. The mirror is logged 1, 5, 15 and 30 s after the sale. "
    "5 -- no sack on the floor: once the drone is parked with its sack and the client's copy shows it, the host unhooks "
    "it with the drone's own dropSack and the client's copy must hide its sack mesh as it reads hasSack clear: "
    "rig: VERDICT dronesack-arm5 PASS, FAIL or INVALID, said by the host; its red is drone_sack_hide_off=1 on the client.")
CFG_FLAG(drone_sack_hide_off, "drone_sack_hide_off", "dev", false, "VOTVCOOP_DRONE_SACK_HIDE_OFF",
    "Developer red arm of the drone sack drill's arm 5: never set; on the client. The client's copy of the drone does not "
    "show or hide its sack mesh with the host's hasSack, as before the mirror followed it, so the sack stays drawn after "
    "the host's unhook and the drill must say 'rig: VERDICT dronesack-arm5 FAIL'.")
CFG_FLAG(drone_sack_sway_off, "drone_sack_sway_off", "dev", false, "VOTVCOOP_DRONE_SACK_SWAY_OFF",
    "Developer red arm of the drone call drill: never set; on the client. The client's copy of the drone does not hand the hanging "
    "sack's sway to its animation, as before the mirror did, so the sack is drawn where the last tick left it and the drill must "
    "FAIL at the sack.")
CFG_ENUM(dronesack_prop, "dronesack_prop", "dev", "cup", "cup|drive", "VOTVCOOP_SACK_PROP",
    "The loose prop of the drone sack drill's arms 2 and 3 (BOTH peers, with dronesack_drill; the two must match): cup is a "
    "prop_C named cup, drive a zip disk (prop_drive_C), the item the drone sack put's fix was proven with.")
CFG_FLAG(container_throwinto_unarmed, "container_throwinto_unarmed", "dev", false, "VOTVCOOP_CONTAINER_THROWINTO_UNARMED",
    "Red arm for the throwinto arm (BOTH peers): the host does not arm the fixtures' baskets and the client does not wait for the mirror's box, "
    "so a thrown drive meets an unarmed box, the engine fires no overlap and n=1 is not recorded.")
CFG_FLAG(container_overlap_reach_red, "container_overlap_reach_red", "dev", false, "VOTVCOOP_CONTAINER_OVERLAP_REACH_RED",
    "Red arm for the throwinto arm (HOST): the host's overlap judge reads the reach term of a held or claimed driver as out of reach, so a held "
    "drive lowered into a box is refused as put_overlap_reach and n=3 is not recorded.")
