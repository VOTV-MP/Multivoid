// coop/config/config_registry_rows_dev_grime.inc -- the [dev] rows of the grime lane (coop/interactables/grime_sync,
// coop/world/spill_sync): its log, the rehost churn's red arm, the clean drill's arms and reds, and the judge's reds.
// Included by config_registry_rows_dev.inc at the place the grime rows stood, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(grime_log, "grime_log", "dev", false, "VOTVCOOP_GRIME_LOG",
    "Diagnostic logging for grime/cleaning sync: each fall sent, each value applied, and every decal an index pass finds, one line each; "
    "and the place census of a world's first full pass, which reads every decal's place again and so runs under this row alone.")
CFG_FLAG(grime_key_measure, "grime_key_measure", "dev", false, "VOTVCOOP_GRIME_KEY_MEASURE",
    "Developer measure of the grime decals' bind key, set on every peer (it changes nothing the lane does): says 'grime-key:' lines, "
    "the digest of the decals each full pass finds, the spill births' class "
    "and location bits, the decals that share a place and differ in rotation or scale, the decals outside the persistent level, "
    "and the stream-outs and their returns.")
CFG_FLAG(grime_replay_watch_off, "grime_replay_watch_off", "dev", false, "VOTVCOOP_GRIME_REPLAY_WATCH_OFF",
    "Developer red arm of the rehost churn (VOTVCOOP_RUN_RELOAD_CHURN=1 VOTVCOOP_RELOAD_HOST=1 VOTVCOOP_RELOAD_CYCLES=2): "
    "never set; the host. The grime lane retires no element as the save replay begins, so each of the replay's deletes of "
    "the level's own decals goes through the end funnel as an end and is counted as lowered. That needs the session "
    "live as the replay runs, which a rehost through the menu does by timing alone: the arm counts only the cycles "
    "whose replay the lane saw, so the red says FAIL on a run that had one, and INVALID when none did.")
CFG_ENUM(clean_drill, "clean_drill", "dev", "off", "off|clean|leaves|leaves_join", "VOTVCOOP_CLEAN_DRILL",
    "Drill, the grime lane on THREE peers (the host and two clients, mp.py --clients 2); set on ALL, with VOTVCOOP_CAN_DIR "
    "on all, on the rig's save (it holds the bucket the targets are picked around). clean -- the first client (VOTVCOOP_CLEAN_ACTOR=host: the host) cleans away, in the "
    "rain's call form (a client with a sponge it spawns and holds, walking to each decal, strokes it until the host's word ends it), one decal of each grime kind near the save's bucket (VOTVCOOP_CLEAN_BUCKET names its key); every peer says whether its copy ended, the actor's last clean (a sentinel decal's fall, behind its "
    "ends on the ordered wire) being the moment each peer decides: 'rig: VERDICT grime-clean PASS|FAIL|INVALID', FAIL "
    "naming the decals that stood and the peer; every peer dumps the grime it holds before and after ('[CLN] all'). leaves -- every peer runs the autumn leaf spawn the wind's timer runs; "
    "every peer must hold the host's fallen leaves at the host's places and none of its own: 'rig: VERDICT grime-leaves "
    "PASS|FAIL|INVALID'. leaves_join -- the late-join answer, TWO peers (the host and the first client, mp.py --clients 1 "
    "--rejoin): the host grows its fallen leaves, the client holds them, then leaves and joins again (its second life run "
    "with leaves_rejoin), and must hold the host's leaves at the host's places: 'rig: VERDICT grime-leaves-join "
    "PASS|FAIL|INVALID' said by the host. Red arms: grime_end_off (clean) and leaves_lane_off (leaves, leaves_join). "
    "It MUTATES the world.")
CFG_FLAG(leaves_rejoin, "leaves_rejoin", "dev", false, "VOTVCOOP_LEAVES_REJOIN",
    "Drill (leaves_join), the REJOINED client's second life only (mp.py --rejoin-env): it needs no barrier with the other "
    "peer, only the host's fresh mark of where its fallen leaves stand, and says it holds them.")
CFG_FLAG(leaves_lane_off, "leaves_lane_off", "dev", false, "VOTVCOOP_LEAVES_LANE_OFF",
    "Developer red arm of the clean drill (leaves): never set; on every peer. The spill lane does not take the fallen "
    "leaves an autumn leaf spawner makes, so the host's are sent to no one and each client keeps its own: the drill must "
    "say 'rig: VERDICT grime-leaves FAIL'.")
CFG_FLAG(blood_lane_off, "blood_lane_off", "dev", false, "VOTVCOOP_BLOOD_LANE_OFF",
    "Developer red arm of the spill drill's blood step (VOTVCOOP_RUN_SPILL): never set; on every peer. The spill lane does "
    "not take a bleeding body's marks (bloodDecalMaster_C, blooder_C), so each peer keeps its own and no other peer holds "
    "them: the drill must say 'spill-drill: VERDICT FAIL'.")
CFG_FLAG(world_blood_off, "world_blood_off", "dev", false, "VOTVCOOP_WORLD_BLOOD_OFF",
    "Developer red arm of the spill drill's world blood step (VOTVCOOP_RUN_SPILL): never set; on every peer. The spill lane does "
    "not take the grime_blood2_C a monster's or a body's own graph leaves (a falling body, the killer birch), so each peer "
    "keeps its own copy's marks and no peer holds the host's: the drill must say 'rig: VERDICT spill-drill FAIL'. The oil "
    "prank's stains are taken by the same rule: oil_drill=live must say 'rig: VERDICT oil FAIL'.")
CFG_ENUM(oil_drill, "oil_drill", "dev", "off", "off|live|join", "VOTVCOOP_OIL_DRILL",
    "Drill (host and slot 1), the oil prank's stains (coop/dev/oil_drill.h): the host runs the prank with slot 1 in the "
    "world (live) or before it is in (join), and slot 1 must hold each stain once at the host's place, and lose the one the "
    "host ends. The host says 'rig: VERDICT oil'. Red: world_blood_off on the host. MUTATES the world.")
CFG_FLAG(poo_lane_off, "poo_lane_off", "dev", false, "VOTVCOOP_POO_LANE_OFF",
    "Developer red arm of the spill drill's poo impact step (VOTVCOOP_RUN_SPILL): never set; on every peer. The spill lane "
    "does not take the grime_poo_C a prop_poo_C leaves where it strikes, so each peer keeps its own copy's splat and no "
    "peer holds the host's: the drill must say 'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(poo_step_watch_off, "poo_step_watch_off", "dev", false, "VOTVCOOP_POO_STEP_WATCH_OFF",
    "Developer red arm of the spill drill's poo step (VOTVCOOP_RUN_SPILL): never set; on the client. The watch on "
    "prop_poo_C.steppedOn is not registered, so the splat of this player's own step reads as an impact's and is removed "
    "as a copy's, and the host is told nothing: the drill must say 'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(spill_class_load_off, "spill_class_load_off", "dev", false, "VOTVCOOP_SPILL_CLASS_LOAD_OFF",
    "Developer red arm of the spill drill's rejoin step (VOTVCOOP_RUN_SPILL, VOTVCOOP_SPILL_REJOIN): never set; on the client. "
    "A decal class this process has not met (the first row of the lane's table the joiner has not loaded, which the host then asks its lane for) is not loaded from the "
    "lane's table, so the host's word is refused and counted: the drill must say 'rig: VERDICT spill-drill FAIL' naming "
    "the refusal.")
CFG_FLAG(blood_replay_off, "blood_replay_off", "dev", false, "VOTVCOOP_BLOOD_REPLAY_OFF",
    "Developer red arm of the spill drill's rejoin step (VOTVCOOP_RUN_SPILL, VOTVCOOP_SPILL_REJOIN): never set; on the host. "
    "A joiner is not sent the blood and poo marks the host recorded, so a joiner whose world does not carry them lacks them: "
    "the drill must say 'rig: VERDICT spill-drill FAIL' naming the marks the rejoined client does not hold.")
CFG_FLAG(spill_word_trace, "spill_word_trace", "dev", false, "VOTVCOOP_SPILL_WORD_TRACE",
    "Developer trace of the spill drill's rejoin step (VOTVCOOP_RUN_SPILL, VOTVCOOP_SPILL_REJOIN): never set outside a drill; on "
    "the client. Says one 'spill-word #n:' line for every host word the spill lane matches to a decal already here or makes: the "
    "decal, how many decals of the class lie at the word's place and how many of them no word is matched to, and, as the drill "
    "counts, which matched decal has ended since. It changes nothing the lane does.")
CFG_ENUM(spill_drill, "spill_drill", "dev", "off",
    "off|twin_clean|twin_layer|key_walk|client_sponge|client_refused|mixed_class|crack_twins|layer_join_a|layer_join_b|mid_join_end|mid_join_born",
    "VOTVCOOP_SPILL_DRILL",
    "Drill arm of the spill drill (VOTVCOOP_RUN_SPILL), set on BOTH peers (two peers, no rejoin). In every arm "
    "but the four JOIN arms each peer waits for the host's drain of its decals first; in a JOIN arm the host stages alone, the client "
    "joins after that, and the host's drain is held until the drill releases it (the join arms' order is told below). Each arm judges the client's decals against the host's by element: the host sends, per decal, its "
    "id, class hash, value, place bits and orientation (one carrier line), and the client must hold a decal bound to each id, of "
    "its class, at its value (the host's marks, crack_twins also turned the same way: |dot| of 0.9999). The compare runs at a fence: the "
    "host lays a marker mark with the game's own falling body, 1.5 m or more from every stroke, and the client compares at the spill "
    "tick that makes it, so everything the host sent before has been applied; a client's strokes are fenced by a drill marker "
    "behind its asks and the host's 'grime-judge: fence slot=<n>' line. A FAIL is said at the first fence that differs: 'rig: "
    "VERDICT spill-drill FAIL -- <arm>: ...'. twin_layer -- the host sponges the falling body's marks to about 40, a second body "
    "lays marks on them (100), and the sponge clicks until the older end while the newer stand; a fence after each stroke. "
    "Red: grime_birth_bind_off. twin_clean -- the host cleans identical twin marks away; at the fence the client holds none. Red: "
    "grime_end_off. client_sponge -- the layered spot, then the client sponges it with the host's judge granting: compare at the "
    "client's fence. Red: grime_ask_off. client_refused -- host row grime_judge_refuse, the client strokes once. Red: "
    "grime_answer_off. mixed_class -- the host sponges a place of two classes; red: grime_bind_class_off. crack_twins -- the two "
    "grime_crack_C a fresh save holds at one place, compared with their orientation; red: grime_orient_off; with the client row "
    "grime_client_index_late both cracks wait for the decals the hub adds after the drain, and the arm waits for the full pass "
    "that follows. key_walk -- a measure arm (with grime_key_measure): the host walks with the director from where it stands to "
    "the KPP gate and back to the base's bed spot, so the grime decals stream out and in: 'spill-drill: key_walk "
    "streamedOut=<k> restream=<m> equal=<e>', PASS when both legs arrived. The four JOIN arms prove a joiner's drain and sweep: the "
    "host stages alone and says 'the host is staged, the client may join' (mp.py --client-after on that line), and with the host row "
    "grime_drain_hold its drain is held until the drill releases it. layer_join_a -- the layered marks, the host strokes under the "
    "hold, and the joiner holds the host's values as they are after the drain-done; red: grime_drain_stale_value. layer_join_b -- "
    "as a, then the host strokes on, a fence after each stroke; red: grime_bit_off. mid_join_end -- a mark stands before the join "
    "and the host ends it under the hold; the joiner's sweep destroys it; red: grime_sweep_off. mid_join_born -- with the client row "
    "grime_client_birth_index_hold, the host lays a mark under the hold after the client says it is armed and ends it; the joiner's "
    "sweep destroys it; red: grime_make_index_off. A client says INVALID, not FAIL, when its sweep was refused because the drain could "
    "not be measured (a decal the host could not mint, a grime message dropped, a bound passed), and mid_join_born says INVALID "
    "without the client row. It MUTATES the world.")
CFG_FLAG(grime_end_off, "grime_end_off", "dev", false, "VOTVCOOP_GRIME_END_OFF",
    "Developer red arm of the clean drill (clean_drill=clean) and of the spill drill's twin_clean arm (VOTVCOOP_RUN_SPILL, "
    "spill_drill=twin_clean): never set; on the host. The grime lane sends no end of a decal that ended, so the clients keep "
    "every decal the host lost and each drill must say 'rig: VERDICT ... FAIL' naming the decals that stood.")
CFG_FLAG(grime_birth_bind_off, "grime_birth_bind_off", "dev", false, "VOTVCOOP_GRIME_BIRTH_BIND_OFF",
    "Developer red arm of the spill drill's twin_layer arm (spill_drill=twin_layer): never set; on the host. A spill birth's decal "
    "is a host element no slot is sent a bind of, so the marks the arm lays have none on the client and the first fence must say "
    "'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(grime_ask_off, "grime_ask_off", "dev", false, "VOTVCOOP_GRIME_ASK_OFF",
    "Developer red arm of the spill drill's client_sponge arm (spill_drill=client_sponge): never set; on the client. A stroke on a "
    "bound decal lowers this copy and asks the host nothing, so the host never falls and the client's fence must say 'rig: "
    "VERDICT spill-drill FAIL'.")
CFG_FLAG(grime_judge_refuse, "grime_judge_refuse", "dev", false, "VOTVCOOP_GRIME_JUDGE_REFUSE",
    "Developer knob of the spill drill's client_refused arm (spill_drill=client_refused): never set elsewhere; on the host. The "
    "judge refuses every ask of a client on a known decal and answers the asker with the host's value, whatever the client's hand "
    "and reach hold.")
CFG_FLAG(grime_answer_off, "grime_answer_off", "dev", false, "VOTVCOOP_GRIME_ANSWER_OFF",
    "Developer red arm of the spill drill's client_refused arm (spill_drill=client_refused, with grime_judge_refuse): never set; on "
    "the host. A refused ask is answered with nothing, so the asker keeps its lowered copy and the fence must say 'rig: VERDICT "
    "spill-drill FAIL'.")
CFG_FLAG(grime_bind_class_off, "grime_bind_class_off", "dev", false, "VOTVCOOP_GRIME_BIND_CLASS_OFF",
    "Developer red arm of the spill drill's mixed_class arm (spill_drill=mixed_class): never set; on the client. A bind takes the "
    "nearest unbound decal within 2 cm of its place whatever its class, one of another class first, so the decal bound to an id is "
    "of the wrong class and the fence must say 'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(grime_gen_off, "grime_gen_off", "dev", false, "VOTVCOOP_GRIME_GEN_OFF",
    "Developer red arm of the hostile drill's grime_stale_gen arm (hostile_drill=grime_stale_gen): never set; on the host. The "
    "judge does not compare an ask's generation with its element's, so an ask under another generation of the id is granted and "
    "the host's decal falls: the arm must say '[HOSTILE-DRILL] grime_stale_gen FAIL'.")
CFG_FLAG(grime_role_check_off, "grime_role_check_off", "dev", false, "VOTVCOOP_GRIME_ROLE_CHECK_OFF",
    "Developer red arm of the hostile drill's grime_gone arm (hostile_drill=grime_gone): never set; on the host. The receive "
    "boundary lets a client's change of an op only the host sends (an end, a fall, an answer) through to the judge, so the "
    "client's end of a decal's element reaches the judge as an ask and the arm must say '[HOSTILE-DRILL] grime_gone FAIL'.")
CFG_FLAG(grime_orient_off, "grime_orient_off", "dev", false, "VOTVCOOP_GRIME_ORIENT_OFF",
    "Developer red arm of the spill drill's crack_twins arm (spill_drill=crack_twins): never set; on the client. The bind and a "
    "waiting element's take both pick the decal turned FARTHEST from the host's, with no floor, so the two cracks of one place "
    "hold each other's ids and the fence must say 'rig: VERDICT spill-drill FAIL' naming the orientation.")
CFG_FLAG(grime_client_index_late, "grime_client_index_late", "dev", false, "VOTVCOOP_GRIME_CLIENT_INDEX_LATE",
    "Developer staging of the spill drill's crack_twins arm (spill_drill=crack_twins): never set elsewhere; on the client. The "
    "scan hub adds no decal to the client's index until the host's drain-done is applied, then one full pass is asked, so every "
    "bind waits as a pending element and the decals enter afterwards.")
CFG_FLAG(grime_sweep_off, "grime_sweep_off", "dev", false, "VOTVCOOP_GRIME_SWEEP_OFF",
    "Developer red arm of the join drill's mid_join_end arm (spill_drill=mid_join_end): never set; on the client. The sweep at the "
    "drain-done destroys nothing, so a decal the host ended after the joiner's save was cut stays, and the sweep's line says "
    "'destroyed=0 (off)'.")
CFG_FLAG(grime_drain_hold, "grime_drain_hold", "dev", false, "VOTVCOOP_GRIME_DRAIN_HOLD",
    "Developer staging of the join drill's arms (spill_drill=layer_join_a, layer_join_b, mid_join_end, mid_join_born): never set "
    "elsewhere; on the host. A joining slot's drain fills its queue at the reset edge and then sends no row until the drill "
    "releases it, so what the host does meanwhile is what the drain must carry.")
CFG_FLAG(grime_drain_stale_value, "grime_drain_stale_value", "dev", false, "VOTVCOOP_GRIME_DRAIN_STALE_VALUE",
    "Developer red arm of the join drill's layer_join_a arm (spill_drill=layer_join_a): never set; on the host. A drain row "
    "carries the value its element held at the slot's reset edge, not the value read as the row is sent, so the joiner shows the "
    "values from before the host's strokes under the hold and the marker fence must say 'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(grime_bit_off, "grime_bit_off", "dev", false, "VOTVCOOP_GRIME_BIT_OFF",
    "Developer red arm of the join drill's layer_join_b arm (spill_drill=layer_join_b): never set; on the host. A drain row sets no "
    "bind bit for its slot, so no later fall of the decal is sent to the joiner and the fence after the first stroke must say "
    "'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(grime_make_index_off, "grime_make_index_off", "dev", false, "VOTVCOOP_GRIME_MAKE_INDEX_OFF",
    "Developer red arm of the join drill's mid_join_born arm (spill_drill=mid_join_born, with grime_client_birth_index_hold): never "
    "set; on the client. The decal a host word made or claimed is not put in the grime index, so the sweep does not take it for a "
    "candidate and the mark the host ended stays: the arm must say 'rig: VERDICT spill-drill FAIL'.")
CFG_FLAG(grime_client_birth_index_hold, "grime_client_birth_index_hold", "dev", false, "VOTVCOOP_GRIME_CLIENT_BIRTH_INDEX_HOLD",
    "Developer staging of the join drill's mid_join_born arm (spill_drill=mid_join_born): never set elsewhere; on the client. From "
    "'grime: sweep armed' the scan hub adds no decal to the client's index, so the spill lane's insertion of a word's decal is the "
    "only route into it.")
CFG_FLAG(grime_rain_open, "grime_rain_open", "dev", false, "VOTVCOOP_GRIME_RAIN_OPEN",
    "Developer red arm of the grime judge's drill (grime_dry): never set; on the host. The rain route of the judge skips its "
    "checks (the host's own rain, the decal's rain test, the roof and the radius), so an empty hand's fall on a dry host is "
    "granted and dry must FAIL.")
CFG_FLAG(grime_hold_off, "grime_hold_off", "dev", false, "VOTVCOOP_GRIME_HOLD_OFF",
    "Developer red arm of the grime judge's drill (grime_last): never set; on the client. The client's clean destroys "
    "its decal as the game wrote it, so the decal is gone before the host's word and the arm must FAIL at the client's "
    "decal gone ahead of the host's end.")
CFG_FLAG(grime_trowel_child, "grime_trowel_child", "dev", false, "VOTVCOOP_GRIME_TROWEL_CHILD",
    "Developer knob of the grime judge's drill (grime_measure): never set; on BOTH peers. The wall fixer the client spawns "
    "and holds for the crack repair is prop_wallfixer_Child_C, the cheat variant, instead of prop_wallfixer_C, and the host "
    "looks for that class in the client's hand record: the crack repair must be granted for a child of the wall fixer.")
CFG_FLAG(grime_sponge_base, "grime_sponge_base", "dev", false, "VOTVCOOP_GRIME_SPONGE_BASE",
    "Developer red arm of the grime judge's drill (grime_mega): never set; on the host. The judge meters every sponge at the "
    "base sponge's strength, not the held class's own, so a stroke of the mega sponge is cut to the base sponge's step and "
    "grime_mega must FAIL at its counters (a cut grant where an end was wanted).")
