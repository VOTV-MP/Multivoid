// coop/config/config_registry_rows_dev_grime.inc -- the [dev] rows of the grime lane (coop/interactables/grime_sync,
// coop/world/spill_sync): its log, the rehost churn's red arm, the clean drill's arms and reds, and the judge's reds.
// Included by config_registry_rows_dev.inc at the place the grime rows stood, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(grime_log, "grime_log", "dev", false, "VOTVCOOP_GRIME_LOG",
    "Diagnostic logging for grime/cleaning sync: each fall sent, each value applied, and every decal an index pass finds, one line each.")
CFG_FLAG(grime_key_measure, "grime_key_measure", "dev", false, "VOTVCOOP_GRIME_KEY_MEASURE",
    "Developer measure of the grime decals' bind key, set on every peer (it changes nothing the lane does): says 'grime-key:' lines, "
    "the digest of the decals each full index pass finds and of the host's index at each connect snapshot, the spill births' class "
    "and location bits, the decals that share a place and differ in rotation or scale, the decals outside the persistent level, "
    "and the stream-outs and their returns.")
CFG_FLAG(grime_replay_watch_off, "grime_replay_watch_off", "dev", false, "VOTVCOOP_GRIME_REPLAY_WATCH_OFF",
    "Developer red arm of the rehost churn (VOTVCOOP_RUN_RELOAD_CHURN=1 VOTVCOOP_RELOAD_HOST=1 VOTVCOOP_RELOAD_CYCLES=2): "
    "never set; the host. The grime lane does not forget its index as the save replay begins, so the replay's deletes of "
    "the level's own decals read as wipes to zero and the save's decals at those places are lowered. That needs the session "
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
    "PASS|FAIL|INVALID' said by the host. Red arms: grime_gone_off (clean) and leaves_lane_off (leaves, leaves_join). "
    "It MUTATES the world.")
CFG_FLAG(leaves_rejoin, "leaves_rejoin", "dev", false, "VOTVCOOP_LEAVES_REJOIN",
    "Drill (leaves_join), the REJOINED client's second life only (mp.py --rejoin-env): it needs no barrier with the other "
    "peer, only the host's fresh mark of where its fallen leaves stand, and says it holds them.")
CFG_FLAG(grime_gone_off, "grime_gone_off", "dev", false, "VOTVCOOP_GRIME_GONE_OFF",
    "Developer red arm of the clean drill (clean): never set; on every peer. A decal's end goes out as a fall to zero, as "
    "it did before the ended mark: every other peer's copy reads zero and stays standing, so the drill must say 'rig: "
    "VERDICT grime-clean FAIL' naming the decals that stood.")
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
    "keeps its own copy's marks and no peer holds the host's: the drill must say 'rig: VERDICT spill-drill FAIL'.")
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
CFG_ENUM(spill_drill, "spill_drill", "dev", "off", "off|twin_clean|twin_layer|key_walk", "VOTVCOOP_SPILL_DRILL",
    "Drill arm of the spill drill (VOTVCOOP_RUN_SPILL), set on BOTH peers (two peers, no rejoin). twin_clean -- a measure arm: "
    "the host's falling body leaves identical twin blood marks at one place, the host holds a sponge, aims at the place and cleans "
    "them with the sponge's own left click until they end, and each peer counts the ends of a decal both lanes carry (the grime "
    "lane's place key and the spill lane's class and spot): 'spill-drill: twin_clean host=<n> client=<m> grime_ends=<g> "
    "spill_ends=<s>', FAIL when the client holds a different number of the marks than the host. twin_layer -- a measure arm: the "
    "host sponges the falling body's marks down to about 40, a second body lays marks on them (100), and the sponge clicks until "
    "the older end while the newer stand. Each stroke takes the same amount off every mark at the place, so the host judges every "
    "mark's value against the game's (its laid value less the amount per stroke since it was laid) at each stroke: FAIL the "
    "moment one holds a lower value or ends early (the grime lane lowered or ended it); then the client's values must match the "
    "host's: 'spill-drill: twin_layer host=<n> (<values>) client=<m> (<values>)'. key_walk -- a measure arm (with grime_key_measure): the "
    "host walks with the director from where it stands to the KPP gate and back to the base's bed spot, so the grime decals "
    "stream out and in: 'spill-drill: key_walk streamedOut=<k> restream=<m> equal=<e>', PASS when both legs arrived. It MUTATES the world.")
CFG_FLAG(grime_end_send_off, "grime_end_send_off", "dev", false, "VOTVCOOP_GRIME_END_SEND_OFF",
    "Developer red arm of the spill drill's twin_clean arm (VOTVCOOP_RUN_SPILL, spill_drill=twin_clean): never set; on the host. "
    "The grime lane sends no end of a decal that ended. Measured: the spill lane's own end of each mark covers it (it ended all "
    "three on the client), so the arm still reads PASS (host=0, client=0) until the two lanes' double ownership of an end is "
    "folded; it must say 'rig: VERDICT spill-drill FAIL' once one lane owns the end.")
CFG_FLAG(grime_judge_off,"grime_judge_off", "dev", false, "VOTVCOOP_GRIME_JUDGE_OFF",
    "Developer red arm of the grime judge's drill (the hostile_drill grime_* arms): never set; on the host. The host applies a "
    "client's grime message as it came, as before the judge: a fall from beyond reach, with nothing in hand, to zero from a "
    "full decal, an ended mark and a refused fall in a joiner's snapshot all stand, so far, notool, gone, fast and joinleak "
    "must FAIL at the host's value.")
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
