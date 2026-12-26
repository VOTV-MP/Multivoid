// coop/config/config_registry_rows_dev_boundary.inc -- the receive boundary's drills: the drills that
// forge what a peer sends and prove the receiving peer's boundary refuses it, grouped as one concept.
// Included from config_registry_rows_dev.inc the way _dev_port.inc is, so each row keeps its place in
// every expansion of the list. Entry forms are config_registry_rows.inc's.
//
// One rule for every row here: a row arms the SENDING side only. The receiving side's gates have no
// knob, no dev branch and no env check, so a drill exercises the real refusal; a drill's red, the
// proof that it can fail, is run on bytes without the gate (the commit before the fix, or a lane that
// deletes the gate in source and never lands), never by a switch in the shipped DLL.

// The admission drill, client side only (the rule above): a knob on the host would make the drill's
// own pass conditional on a bypass existing in shipped code.
CFG_ENUM(auth_drill, "auth_drill", "dev", "off", "off|corrupt|silent|mismatch",
    "VOTVCOOP_AUTH_DRILL",
    "Sabotage THIS CLIENT's identity proof, to prove the host refuses it. corrupt = "
    "send a flipped signature; silent = open the exchange and never answer. Both must "
    "leave this peer unseated and with no save. mismatch = pretend we were sent to a "
    "DIFFERENT host than the one that answered, which THIS peer must refuse itself "
    "-- it is the only arm whose refusal is ours, not the host's. "
    "Drill only.")

// The hostile-peer drill: a client sends deliberately malformed coop packets of a chosen kind and the
// receiving host judges whether the boundary refused them WITHOUT stalling the session, the verdict
// printed by the mod so the rig reads a marker. Set on BOTH peers: the client sends, and on the host
// the row only names the judge; it changes nothing the host's gates do. Off by default.
CFG_ENUM(hostile_drill, "hostile_drill", "dev", "off",
    "off|signal_park|chat_ill_formed|prop_convert|reliable_flood|repeat_join|repeat_world_ready|"
    "repeat_save_request|record_bad_classes|bad_alarm|bad_prop_key|bad_prop_spawn|bad_hand_class|"
    "bad_hand_family|keep_latest|chat_flood|world_latest|kerfur_flood|kerfur_forged|remover_far|remover_hidden|remover_flood|"
    "act_far|act_gone|act_wrongfamily|act_bad_commit|act_notyet|act_flood|act_flood_early|"
    "bad_destroy_eid|eid_type_off|bury_dig|bury_use|"
    "explosion_malformed|explosion_duplicate|explosion_unknown_shot|explosion_consumed|explosion_no_launcher|"
    "explosion_origin|explosion_reach|explosion_not_seated|explosion_no_explosive|explosion_hand_bound|"
    "explosion_story|explosion_wait_behind_shot|explosion_not_ready|explosion_evicted|explosion_flood|"
    "explosion_rejoin|explosion_self_clamp|explosion_sticky_cap|"
    "ignite_malformed|ignite_no_tool|ignite_torch_attempt|ignite_torch_ignite|ignite_reach|ignite_not_rocket|"
    "ignite_not_ready|ignite_flood|"
    "atv_state_forge|atv_seat_forge|atv_takeover_forge|atv_explode_forge|"
    "cord_malformed|cord_bad_op|cord_reach|cord_flood|cord_dead_sender|"
    "coffee_malformed|coffee_wrong_class|coffee_reach|coffee_flood|coffee_forged_record|coffee_dead_sender|"
    "grime_measure|grime_last|grime_far|grime_notool|grime_gone|grime_fast|grime_rain|grime_dry|grime_joinleak|grime_mega|grime_stale_gen|"
    "dingus_report|kdress_ask|bucket_ask|prefs_malformed|build_signature",
    "VOTVCOOP_HOSTILE_DRILL",
    "Receive-boundary drill (BOTH peers). signal_park: a client floods refused saved-signal rows "
    "(size 0, so the game's own gate rejects each) and the host must keep them from filling the apply "
    "park and pausing the receive loop, while an honest saved signal sent behind them still applies. "
    "chat_ill_formed: a client sends an ill-formed UTF-8 chat line; the host must refuse it and keep a "
    "well-formed one sent behind it at the drills' chat spacing. prop_convert: a client sends a trash re-skin, which only the host "
    "authors, then an honest trash spawn behind it on the same lane; the host must not apply the re-skin, "
    "and judges once the spawn is bound. reliable_flood: a client sends a burst under the most an honest "
    "client may send at once, then one far over it, each followed by a chat line; the host must keep the link "
    "after the first and end it after the second, and the client judges by the code it was given. Pin the "
    "client's net.sendrate_kbs so the bursts arrive at the link's pace. repeat_join: a joined client re-sends "
    "its own Join twice, then a chat line; the host must answer no repeat Join and keep the link, and judges "
    "by its own answered-Join count at the chat line. repeat_world_ready: a joined client re-sends its "
    "world-ready announce six times; the host must run only the burst's worth of connect replays and then end "
    "this client, and the client judges by the code it was given. repeat_save_request: a joined client asks "
    "the host for its world save a second time; the host must end this client, and the client judges by the "
    "code it was given. record_bad_classes: a joined client sends one PropSaveDataIntent for a real covered "
    "prop's key whose record carries ~1024 unknown class names; without the fix the host walks the whole object "
    "array per name resolving each, and the host judges by its own whole-array walk count across a sentinel "
    "spawn (a large rise FAILs, zero PASSes). bad_alarm: a joined client sends a burst of AlarmState; without "
    "the fix an unbound alarm trigger re-walks the array per message. A world with the trigger bound cannot "
    "stage it, so this arm FAILs on an observed walk and is otherwise INCONCLUSIVE (the alarm fix is proven by "
    "code). bad_prop_key: a joined client sends 64 PropDestroys with no element id and keys no prop holds, "
    "then a sentinel spawn; bad_prop_spawn: 16 keyed spawns of a loaded class away from every instance of "
    "it, then the sentinel. For both the host judges by its own whole-array walk count at the sentinel (at or "
    "past half the walks a scan per message would pay FAILs). bad_hand_class: a joined client says its hand "
    "holds the engine's base actor class, which is not a prop, then sends a chat line; the host must not keep "
    "that class for the slot nor build a mirror of it, and judges at the chat line. bad_hand_family: the same, "
    "naming the per-player inventory container's class in capitals (class names compare without case); the "
    "host must not keep it. keep_latest: a joined client sends, in one tick, 120 skin, nameplate, nick colour and "
    "hand changes each alternating two values, then a last value of each; the host judges by its own counts that "
    "it applied no more of each than the kind's budget pays over the drain it measured, then that each last value "
    "still owed was paid (a kind "
    "the burst left holding its last value owes nothing and is not judged). chat_flood: a joined client sends ten "
    "chat lines in one tick, then one line once the first is back and the debt is waited out, then four lines 0.9 s "
    "apart once that one is back and the bucket refilled; the host must commit the burst's first line only, the "
    "next line, and three of the four, and judges by its own lobby record. world_latest: a joined client sends, in "
    "one tick, 120 alarm, bed and laptop-power values alternating two, then a last one; the host must apply each at "
    "its budget, still apply the last, and its laptop settle on it. kerfur_flood: a joined client sends, in one "
    "tick, 121 kerfur menu commands and 121 form conversion requests, each naming an unused host-range id; the host "
    "must run each kind at its pace and no more than its cap, judged by its own per-sender counts. kerfur_forged: a "
    "joined client sends five get_reports blobs, each forged one way (a record of a class that is no floppy disc, a "
    "record past the byte cap, a stray byte after the record, a record on a command that takes none, an unknown flag "
    "bit); the host must refuse all five before the serve, run none and build no copy. remover_far: a "
    "joined client asks the host to remove a real prop from a point 2000 uu off its camera; the host must answer "
    "OutOfSight and nothing else. remover_hidden: a joined client asks for a host prop its camera cannot see, from its "
    "real camera; the host must answer OutOfSight. remover_flood: a joined client sends, in one tick, 121 remover "
    "requests each naming an unused host-range id; the host must serve them at the lane's pace and no more than its "
    "cap, judged by its own per-sender counts. bad_destroy_eid: the host binds a bare actor as a world-actor element and "
    "a joined client sends one PropDestroy naming that element; the host must leave the actor alive, judged at the "
    "message. eid_type_off: the red of bad_destroy_eid, an eid resolves to its actor whatever its element type, so the "
    "actor dies and the arm FAILs. "
    "bury_dig: a joined client forges five BuryAsk digs (no hand, a far place, the air, two at once, a 65th hole) and judges at each "
    "answer that the host refused it for its own reason; red bury_judge_off (the host grants every ask). "
    "bury_use: the host digs two holes (one by the client, one far) and the client forges six uses and fills of them (the far hole, a hole id never "
    "given, a record whose class is not the hand's, an erie plush, a plant row, a ball eid never given) and judges at each answer that the host "
    "refused it for its own reason; red bury_judge_off (the host runs the verb for the far hole). "
    "act_*: A3-D2a's take-or-use requests forged against the host. "
    "explosion_*: a joined client forges shots and explosion requests against the host, one refusal reason per arm "
    "(or the shot table, the queue, the eviction, the sticky cap, the not-ready and the rejoin mechanisms); the host judges by "
    "accounting, every message one accept or one refusal, against its counters since its session start. "
    "ignite_*: a joined client forges salt rocket light requests against the host, one refusal reason per arm "
    "(or the not-ready, the flood and the accepted torch light); the host judges by the same accounting. "
    "atv_*: a joined client forges raw ATV messages against the host, in phases: atv_state_forge (blocks for an ATV the "
    "host syncs), atv_seat_forge (ill-formed, unknown, out-of-reach and paced sits and a leave), atv_takeover_forge "
    "(takeovers of a seated ATV and a burst past the pace) and atv_explode_forge (blast requests from a non-syncer, "
    "ill-formed, and twice from the syncer); the host judges each phase by its counters, and a counter the phase does "
    "not name must not move. "
    "cord_*: a joined client forges cord link claims against the host: cord_malformed (a claim one byte short, a "
    "cord key past the wire), cord_bad_op (a canonical and a seed end from a client), cord_reach (a claim on a cord "
    "2000 uu away), cord_flood (20 claims in one tick, 12 taken and 8 refused by the rate window) and "
    "cord_dead_sender (a well-formed claim sent while the client's own player is dead: refused as dead and answered); "
    "the host judges by its counters, every message one outcome, every answered claim also counted by the client. "
    "coffee_*: a joined client forges coffee presses and a record against the host: coffee_malformed (a press one "
    "byte short, a key past the wire), coffee_wrong_class (a press on a crowbar's key), coffee_reach (a press on a "
    "maker 2000 uu away), coffee_flood (20 presses in one tick: 8 run, 12 refused for a full queue), "
    "coffee_forged_record (the client's record of the host's maker with hasCup set: refused, nothing published) and "
    "coffee_dead_sender (a well-formed press sent while the client's own player is dead: refused as dead); the "
    "host judges by the coffee lane's counters, every message one outcome. "
    "grime_*: the host's judge of a client's grime fall (coop/interactables/grime_judge), each arm one message on a decal the host picks "
    "from the client's puppet: grime_far (a fall from a decal 3000 cm away, a sponge in hand), grime_notool (an empty hand), "
    "grime_gone (an end of a decal's element, which only the host sends: the receive boundary refuses and counts it, the judge sees none, the decal stands), grime_fast (a fall to zero from a full decal: granted cut to one "
    "step, the asker told the host's value), grime_rain (the host raining, an empty hand: the rain route grants one rain step), "
    "grime_dry (the host dry, an empty hand, a decal in the rain's radius) and grime_joinleak (grime_far, then the client leaves and rejoins: "
    "mp.py --rejoin --rejoin-marker \"[HOSTILE-DRILL] grime_joinleak CLIENT LIFE DONE\" --rejoin-env VOTVCOOP_GRIME_DRILL_REJOIN=1; its decal at world-ready must read the host's unchanged value); grime_last (the client's real stroke to the end of a decal: held at zero until the host's "
    "word, the host destroys it, the end reaches the client) and grime_measure (real strokes with a sponge, then a wall fixer "
    "use: logs, and says whether the destroy hold fired) and grime_mega (the client holds a prop_sponge_mega_C and its one real "
    "stroke takes a fresh decal past its end: the host grants it to the end at the mega's own strength, counted ended with no cut) and grime_stale_gen (an ask for a bound decal under another generation of its id, a sponge in hand within reach: refused and counted, the host's value unmoved). The client walks to a decal it needs near (the bot director) and "
    "holds a sponge it spawns; the host judges by the judge's counters and the value it holds. Reds: "
    "grime_hold_off, grime_rain_open, grime_sponge_base (grime_mega), grime_gen_off (grime_stale_gen) and grime_role_check_off (grime_gone). Set VOTVCOOP_GRIME_LOG=1 on both for the measure, and VOTVCOOP_GRIME_TROWEL_CHILD=1 on both "
    "to repair the crack with the cheat variant of the wall fixer (prop_wallfixer_Child_C). "
    "dingus_report: the host's judge of a client's found report refuses a key that is empty or longer than the wire, a "
    "payload of the wrong length, a plain prop's key and a dingus out of reach, counts each under its own reason and "
    "keeps the found set as it was; a client sends all of them in one tick, 13 messages, and the host judges by the "
    "dingus lane's counters, every message one outcome. "
    "kdress_ask: a client forges the Omega outfit asks (prop_act families 4 and 5: a row no table has, a row the hand never "
    "held, an Omega out of reach, the same hold put on twice, a take-off flood past its drop budget) and 273 pats (a short "
    "payload, an eid with no Omega, an Omega out of reach, a flood past the pat budget), one at a time for the asks and in one "
    "tick for the pats; the host judges by the prop_act and pat counters' exact deltas per reason. "
    "bucket_ask: a client forges the bucket verbs' asks (prop_act families 6..11: a soap amount of 99, a mix need the host's copy does "
    "not give, a transfer direction 2, a family aimed at a prop of another kind, a dip branch the host's soap contradicts, an ask on a "
    "target another ask reserved), one at a time, each after the host's reply to the one before; the host judges by the prop_act "
    "counters' exact deltas per reason, and the red judge (bucket_red) makes the first forged ask be granted. "
    "prefs_malformed: a client sends malformed player-choice packets (a nameplate and a nick colour one byte long, one byte "
    "short and with a flag of 2; a skin one byte long, one byte short and with a name length of 49; a name one byte long, one "
    "byte short and of 81 bytes), then one well-formed "
    "nameplate change; the host must refuse and count each malformed one, answer each with its own value for the client's "
    "slot, keep the stored values unchanged until the last one and apply it; red prefs_check_legacy. "
    "build_signature: a client whose claim carries a signature (build_claim_file) sends, ahead of its Join, a "
    "BuildSignature of 64 bytes, one of 66, one with key id 0, its real one and the same again, then one more after "
    "the Join; the host must refuse size 2, key 1, twice 1 and late 1 by its own counts, keep the link and mark the "
    "client signed; red buildmark_red=size. "
    "Drill only.")

// The act drill: an honest client takes and uses shared props through the real verbs, and the host judges what it
// answered and committed. Set on BOTH peers (the host spawns and judges, the client acts); it arms the sending side
// only, like the rows above.
CFG_ENUM(prop_act_drill, "prop_act_drill", "dev", "off", "off|honest|race|depart|edge|snack|convert", "VOTVCOOP_PROP_ACT_DRILL",
    "Drill (host and clients): A3-D2a -- a client's take or use of a shared prop asks the host first. honest: one client "
    "takes and uses each family; race: two clients and the host contend for one prop (with --observer); depart: a "
    "client leaves holding a reservation and a newcomer takes its slot (with --rejoin); edge: the windows; snack: a "
    "client's use of world snacks (a sip, a full eater, a beer's open and sip, the host's own use cancelled for a "
    "reservation, a client copy that ends while the host's lives, the last use of a chips, a beer and a wine, the hold "
    "of a spilled beer, a mirrored beer hung upside down that must not spill); convert: a client's use of the Arirals' "
    "bomb box, each raw food, a cookie tray, a bread mold bread and the lantern prank's notepad is run on the host, and "
    "with --rejoin a joiner then sees what the host made (its verdict is the joiner's). Lines tagged [ACT-DRILL]; the "
    "host's PASS line ends the other phases.")
CFG_FLAG(ask_withdraw_off, "ask_withdraw_off", "dev", false, "VOTVCOOP_ASK_WITHDRAW_OFF",
    "Developer red arm of the ask drill and of the act drill's late step: never set (CLIENT). 1 makes the client send no "
    "withdrawal for an ask it gives up, at its bound or when a newer wish supersedes it, so the host keeps counting the "
    "ask and grants what nobody waits for: the ask drill must FAIL with a Q and the edge phase at its late step.")
CFG_FLAG(d2a_snacks_off, "d2a_snacks_off", "dev", false, "VOTVCOOP_D2A_SNACKS_OFF",
    "Developer red arm of the act drill's snack phase: never set. The snack family is routed native: a client's action "
    "4 on a world snack is not asked of the host, so the copies' uses diverge and the phase must FAIL.")
CFG_FLAG(beer_tick_gate_off, "beer_tick_gate_off", "dev", false, "VOTVCOOP_BEER_TICK_GATE_OFF",
    "Developer red arm of the act drill's snack phase (CLIENT): never set. The beer's row of the food tick gate lets a "
    "peer copy's own tick run, so a mirrored beer turned upside down runs its own spill tick and the mirror-spill arm "
    "must FAIL at the first tick of its hold that ran.")
CFG_FLAG(prop_act_convert_off, "prop_act_convert_off", "dev", false, "VOTVCOOP_PROP_ACT_CONVERT_OFF",
    "Developer red arm of the act drill's convert phase: never set (HOST). 1 makes the host skip running the conversion of "
    "any converting prop a client uses, so the phase must FAIL at its first step, the bomb box, with "
    "\"bomb box: the host processed the commit with no conversion: 0 conversions on the host, 1 expected\".")
CFG_STRING(prop_act_convert_rows, "prop_act_convert_rows", "dev", "", "VOTVCOOP_PROP_ACT_CONVERT_ROWS", false,
    "Developer (host and clients, the same value on every peer): the act drill's convert phase runs only the rows named, "
    "comma-separated (bomb box, raw patty, raw sausage, burger dough, hotdog dough, cookie tray, bread mold bread, "
    "notepad); empty runs every row. A "
    "filtered run has no joiner finale: the host's PASS ends it. A name that is no row makes the phase INVALID. With "
    "prop_act_convert_off=1 and bomb box alone, the phase must FAIL at the bomb box's row.")
CFG_FLAG(prop_act_ariral_off, "prop_act_ariral_off", "dev", false, "VOTVCOOP_PROP_ACT_ARIRAL_OFF",
    "Developer red arm of the act drill's convert phase: never set (HOST). 1 leaves the Arir Slapper out of the "
    "enrolment, so the Ariral the lantern prank's notepad mints is never mirrored and the notepad step must FAIL with "
    "\"has no element after the spawn catch drained\".")
CFG_FLAG(prop_act_convert_join_red, "prop_act_convert_join_red", "dev", false, "VOTVCOOP_PROP_ACT_CONVERT_JOIN_RED",
    "Developer red arm of the act drill's convert phase: never set (HOST). 1 leaves the props the conversions made out of the "
    "rejoiner's join snapshot, so the rejoined client must FAIL with \"no mirror of converted eid N after the snapshot\".")
CFG_FLAG(snack_resend_off, "snack_resend_off", "dev", false, "VOTVCOOP_SNACK_RESEND_OFF",
    "Developer red arm of the act drill's snack phase: never set. The host does not send a requester whose snack copy "
    "ended (while the host's lives) the snack's birth again, so the copy stays gone there and the respawn arm must FAIL.")
CFG_FLAG(snack_wrapper_refusal_off, "snack_wrapper_refusal_off", "dev", false, "VOTVCOOP_SNACK_WRAPPER_REFUSAL_OFF",
    "Developer red arm of the act drill's snack phase: never set. A client's replay of a snack's last use keeps the "
    "wrapper its own script births, beside the host's, so two wrappers stand on the client and the phase must FAIL.")
CFG_FLAG(prefs_check_legacy, "prefs_check_legacy", "dev", false, "VOTVCOOP_PREFS_CHECK_LEGACY",
    "Developer red arm of the prefs_malformed drill (HOST, never set): the receive checks of the player-choice packets, the "
    "Join prefs byte and the roster row run as before the exact check -- a size at or above the minimum, any nonzero flag, "
    "no unknown-bits check, no row tail check -- so the malformed packets are applied and the arm must FAIL.")
