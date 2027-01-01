// coop/config/config_registry_rows_dev_prop_props.inc -- the [dev] rows of the prop-properties tool's lane (its red
// arms) and of the prop-rest lane's drills and their red arms. Included by config_registry_rows_dev.inc after the woodchipper rows, so each row keeps its place in every
// expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_props_gate_off, "prop_props_gate_off", "dev", false, "VOTVCOOP_PROP_PROPS_GATE_OFF",
    "Developer red arm of the prop-properties drill: never set. A client's press of the toolgun's prop-properties tool "
    "is not cancelled and not sent to the host, so it runs on the client's copy alone and the host's copy keeps its "
    "flags.")
CFG_FLAG(prop_props_judge_off, "prop_props_judge_off", "dev", false, "VOTVCOOP_PROP_PROPS_JUDGE_OFF",
    "Developer red arm of the prop-properties drill: never set. The host's judge of a client's press skips its check of "
    "the player's right to the tool, so a press from a player the host has withheld it from is applied.")
CFG_FLAG(prop_props_park_selftest, "prop_props_park_selftest", "dev", false, "VOTVCOOP_PROP_PROPS_PARK_SELFTEST",
    "Selftest (either peer, once per process, in the first tick): the order in which the prop-properties tool's states "
    "wait for a held copy and replay, on stated inputs -- a newer state that reached the copy directly is never "
    "overwritten by the older one parked for it, the newest parked state wins, a gone copy is forgotten, a copy held past "
    "the warning keeps its state for the hold's end. Prints \"prop_tool_park selftest: ALL PASS\" or FAIL.")
CFG_FLAG(prop_props_park_selftest_break, "prop_props_park_selftest_break", "dev", false, "VOTVCOOP_PROP_PROPS_PARK_SELFTEST_BREAK",
    "Red arm of the park selftest: never set. The first case does not supersede the older parked state, so the "
    "replay applies it over the newer press and the selftest must print FAIL.")
CFG_FLAG(body_push_drill, "body_push_drill", "dev", false, "VOTVCOOP_BODY_PUSH_DRILL",
    "Drill (BOTH peers, default off): a client's body walks into a prop and both copies must come to rest alike. The host "
    "spawns a woodchipper before the client's puppet on measured open ground, taller than the step the client's character "
    "climbs; the client's director walks it into the woodchipper five times. At each push's rest the client says its copy's "
    "pose and the host compares it with its own, within 1 cm and 1 degree. The host says rig: VERDICT body-push PASS, FAIL "
    "(a push rested apart: said at that push) or INVALID.")
CFG_FLAG(body_push_lean, "body_push_lean", "dev", false, "VOTVCOOP_BODY_PUSH_LEAN",
    "The body-push drill's lean arm (BOTH peers, with body_push_drill): the client's body walks into the prop, walks up "
    "against it again as the host's row takes it, stays there for 1200 ticks and then pushes it on, five times. FAIL: the "
    "prop stands still under the press and the host's row on it stays open, so the client could not push it.")
CFG_FLAG(setdown_drill, "setdown_drill", "dev", false, "VOTVCOOP_SETDOWN_DRILL",
    "Drill (BOTH peers, default off): a heavy prop a client lets go and walks into. The host spawns one taller than a step "
    "on measured open ground; the client takes it and lets it go twice (it steps back, measured only; it walks into it). "
    "PASS: the host's row on the second let-go ends with the body awake. FAIL: it stays open while the guest stands against "
    "it. Red: still_end_off (host). The host says rig: VERDICT setdown PASS, FAIL or INVALID. With setdown_held the run is "
    "instead the one held case, where the host moves its copy under the client's still hand and it must come back.")
CFG_FLAG(setdown_held, "setdown_held", "dev", false, "VOTVCOOP_SETDOWN_HELD",
    "The set-down drill's held case alone (BOTH peers, with setdown_drill): the client takes the heavy prop and keeps it "
    "still in its hand; once the host's copy has lain still under it for 60 ticks, the host writes the copy 100 cm up, as "
    "the game itself can. PASS: the copy is back within 1 cm and 1 degree. FAIL: it is still away after 60 ticks. INVALID: "
    "a step could not run, the hand never held still, the copy did not take the write, or the hand let go.")
CFG_FLAG(body_push_off, "body_push_off", "dev", false, "VOTVCOOP_BODY_PUSH_OFF",
    "Developer red arm of the body-push drill: never set outside a drill's run (the constraint-join drill requires it, so a "
    "body's push never gives a member its row). The host sees a body's push and streams nothing for it, so in the "
    "drill's last leg, where the host's own player walks into the prop, the host's copy and the client's rest each by their "
    "own physics (or no host row opens) and the drill must say FAIL at that leg. A client's push is its own claim and is not "
    "affected; one that rests apart first says INVALID, since it is not what this red turns.")
CFG_ENUM(coast_drill, "coast_drill", "dev", "off", "off|letgo|unelected|join|fixed|fixed_guest|fixed_join|pinned|pinned_join|freed",
    "VOTVCOOP_COAST_DRILL",
    "Drill (BOTH peers): a crate a hand lets go of must come to rest alike on both peers. The host spawns a crate on "
    "measured open ground; letgo: the host grabs it by the director's aimed grab and lets go (a plain release); unelected: "
    "the client does, and the host, which elects no syncer for a release with no throw, flies it; join: the host holds it "
    "until a joiner is loading, lets go, and the crate rests before the joiner's world is up (run with the rig's rejoin: "
    "the client's life 1 prints REJOIN-NOW once the host holds the crate). The client says its copy's rest pose and the "
    "host compares it with its own, within 1 cm and 1 degree, and requires the drive's End to have reached the client's "
    "copy. fixed, fixed_guest and fixed_join: the crate is fixed in the air as the game's lockObject does (dropped, its body "
    "put to sleep) by the host, by the client, and by the host while a joiner loads, and must hang alike on both; pinned: "
    "the host then nails it to a static crate, pinned_join: nails it in the hand while "
    "a joiner loads, freed: nails it in the hand, then takes the nail away, and the crate must fall alike on both. "
    "rig: VERDICT coast-<arm> PASS, FAIL or INVALID.")
CFG_FLAG(hung_off, "hung_off", "dev", false, "VOTVCOOP_HUNG_OFF",
    "Developer red arm of the coast drill's fixed_guest arm: never set outside a drill's run. A prop let go asleep is not put "
    "to sleep on the other copies and the host follows no hanging prop (coop/props/hung_props), so the host's copy falls and "
    "the drill must say FAIL at the copies' gap. Arm fixed passes with it: there the host's own row still ends at its pose.")
CFG_FLAG(hung_wake_off, "hung_wake_off", "dev", false, "VOTVCOOP_HUNG_WAKE_OFF",
    "Developer red arm of the coast drill's freed arm: never set outside a drill's run. The host does not read whether a "
    "hanging prop woke (coop/props/hung_props), so the client's crate falls by its own physics and the drill must say FAIL "
    "at the fallen crates' gap or at the End that never reached the client.")
CFG_FLAG(record_wakes, "record_wakes", "dev", false, "VOTVCOOP_RECORD_WAKES",
    "Developer red arm of the coast drill's fixed_join arm: never set outside a drill's run. A prop at rest whose save record "
    "is applied stays awake (ue_wrap/actors/save_record), so the joiner's hanging crate falls and the drill must say FAIL at "
    "the copies' gap.")
CFG_FLAG(coast_letgo_off, "coast_letgo_off", "dev", false, "VOTVCOOP_COAST_LETGO_OFF",
    "Developer red arm of the coast drill: never set. The host flies no let-go: a prop a hand lets go of falls by each "
    "peer's own physics and no End reaches the client's copy, so the drill must say FAIL at the copies' gap. Run it with "
    "body_push_off set too, or the host's own body flies the crate in the let-go's place (the drill then says FAIL by "
    "the cause). The coast drill's join arm has no red: its snapshot carries the host's pose whatever flew the crate.")
CFG_FLAG(client_end_coast_off, "client_end_coast_off", "dev", false, "VOTVCOOP_CLIENT_END_COAST_OFF",
    "Developer red arm (host): never set. The host opens no row of its own on a prop a client brought to rest, so a move "
    "of the host's copy reaches nobody, and the body-push drill must say FAIL at the push it shoves the copy after.")
CFG_FLAG(still_end_off, "still_end_off", "dev", false, "VOTVCOOP_STILL_END_OFF",
    "Developer red arm (either peer): never set. A still, awake prop's row, the host's coast or a client's synced one, waits "
    "for the body's sleep even with a player beside it, "
    "which a figure against it can prevent, so the set-down drill, and the body-push drill with body_push_lean, must say "
    "FAIL.")
CFG_FLAG(still_again_off, "still_again_off", "dev", false, "VOTVCOOP_STILL_AGAIN_OFF",
    "Developer red arm (host): never set. An open row on a still, awake body says its pose once and not again each second, so "
    "a client that lost that one pose keeps a copy no row moves. With prop_drive_lose_first the parts' rest drill must FAIL.")
CFG_FLAG(prop_drive_lose_first, "prop_drive_lose_first", "dev", false, "VOTVCOOP_PROP_DRIVE_LOSE_FIRST",
    "Developer knob (a client): never set. The first pose of each driven prop's generation is thrown away on arrival, as the "
    "network can lose it, so a drill shows that a prop which stands still is still taken over.")
CFG_FLAG(slow_rate_off, "slow_rate_off", "dev", false, "VOTVCOOP_SLOW_RATE_OFF",
    "Developer red arm of the streamed props' slide (the peer that shows the copies): never set. A gap over 250 ms between "
    "two rows is a stop whatever the prop was doing, the delay stays at most 200 ms and the write gate at 0.05 cm, so a "
    "prop that gets a few poses a second moves in steps and stands between them.")
CFG_FLAG(zero_gravity_off, "zero_gravity_off", "dev", false, "VOTVCOOP_ZERO_GRAVITY_OFF",
    "Developer red arm (host): never set. The zero gravity event's props get no rows, so they float for the host alone.")
CFG_FLAG(zero_gravity_show_off, "zero_gravity_show_off", "dev", false, "VOTVCOOP_ZERO_GRAVITY_SHOW_OFF",
    "Developer red arm (host): never set. No cue of the zero gravity event is sent, so no guest sees its ship, its "
    "light or its hum.")
CFG_FLAG(zero_gravity_circle_off, "zero_gravity_circle_off", "dev", false, "VOTVCOOP_ZERO_GRAVITY_CIRCLE_OFF",
    "Developer red arm (host): never set. The zero gravity event always gathers round the host's camera, so with only "
    "a guest in its box it floats the props round a host who is away.")
CFG_FLAG(zero_gravity_aim_off, "zero_gravity_aim_off", "dev", false, "VOTVCOOP_ZERO_GRAVITY_AIM_OFF",
    "Developer red arm (host): never set. A guest's photo during the zero gravity event is judged by where the guest's "
    "body faces, not by its aim, so one taken looking at the floor still counts when the body faces the ship.")
CFG_FLAG(trasher_push_off, "trasher_push_off", "dev", false, "VOTVCOOP_TRASHER_PUSH_OFF",
    "Developer red arm (host): never set. The prop the base trasher throws gets no row, so it flies on the host alone "
    "and every guest's copy stays where it lay.")
CFG_INT(letgo_release_delay_ms, "letgo_release_delay_ms", "dev", 0, 0, 400, "VOTVCOOP_LETGO_RELEASE_DELAY_MS",
    "Developer knob of the coast drill's letgo arm (a client; 0 = off): the client holds each reliable prop release it "
    "receives for this many milliseconds before applying it, so the host's let-go row reaches the copy while the hand "
    "still holds it, the order a hand's release and a drive row sometimes take on their own. Kept under 500, the hand "
    "lane's stream-silence release, which would end the hand's drive before the held release arrives. The arm says "
    "INVALID when no yield was kept pending on the client.")
CFG_FLAG(letgo_unyield_off, "letgo_unyield_off", "dev", false, "VOTVCOOP_LETGO_UNYIELD_OFF",
    "Developer red arm of the coast drill's letgo arm: never set. The client drops the yield it kept pending on a hand's "
    "release instead of lifting it, so the let-go row's End is dropped as it was and the copy stays where the hand left "
    "it: run with letgo_release_delay_ms set, the drill must say FAIL at the copies' gap.")
CFG_FLAG(fireext_claim_off, "fireext_claim_off", "dev", false, "VOTVCOOP_FIREEXT_CLAIM_OFF",
    "Developer red arm of the fire extinguisher drill's runaway arm (host): never set. The host does not claim an "
    "extinguisher while its runaway thrust flies it, so the flight (started once the let-go's own drive has ended) is not "
    "streamed and the client's copy stays where it fell: the drill must say FAIL by the copies' divergence, far past the "
    "bound. Run it with body_push_off set too, so no body's push streams the flight.")
CFG_FLAG(fireext_cancel_off, "fireext_cancel_off", "dev", false, "VOTVCOOP_FIREEXT_CANCEL_OFF",
    "Developer red arm of the fire extinguisher drill's runaway arm (client): never set. A client's copy is not refused its "
    "own shoot, so the leg where its own copy takes damage lets it thrust and the drill must say FAIL at that leg. A host "
    "leg that rests apart first says INVALID, since the cancel was not what it turned.")
CFG_FLAG(fireext_names_off, "fireext_names_off", "dev", false, "VOTVCOOP_FIREEXT_NAMES_OFF",
    "Developer red arm of the fire extinguisher drill (both peers): never set. The thrust lane does not resolve the "
    "extinguisher's class names, and the drill never does, so every read of an extinguisher is false: once the lane has "
    "ticked, the drill logs FAIL on both peers and stops, and the runaway arm's host says the FAIL verdict.")
CFG_FLAG(fireext_ask_off, "fireext_ask_off", "dev", false, "VOTVCOOP_FIREEXT_ASK_OFF",
    "Developer red arm of the fire extinguisher drill's runaway arm (client): never set. A client's copy is still refused "
    "its own shoot but asks the host for nothing, so the leg where the client's copy takes damage leaves the host's copy "
    "still and the drill must say FAIL at that leg, with no answer from the host.")
CFG_FLAG(fireext_thrust_say_off, "fireext_thrust_say_off", "dev", false, "VOTVCOOP_FIREEXT_THRUST_SAY_OFF",
    "Developer red arm of the fire extinguisher drill's runaway arm (host): never set. The thrust lane sends no thrust "
    "state (op 0): a client's copy shows nothing of the host's runaway, and the drill must say FAIL in the first leg at "
    "the host's thrust end, with no thrust read on the client.")
CFG_FLAG(fireext_mirror_ray_off, "fireext_mirror_ray_off", "dev", false, "VOTVCOOP_FIREEXT_MIRROR_RAY_OFF",
    "Developer red arm of the fire extinguisher drill's spray arm (either peer): never set. No peer casts the game's "
    "extinguishing ray from a hand mirror, so a fire burning in the world of a peer that did not spray burns on and the "
    "drill must say FAIL at the end of the spray.")
CFG_FLAG(fireext_snapshot_off, "fireext_snapshot_off", "dev", false, "VOTVCOOP_FIREEXT_SNAPSHOT_OFF",
    "Developer red arm of the fire extinguisher drill's spray_join arm (host): never set. The join snapshot sends a joiner "
    "neither the sprays nor the thrusts, so the joiner shows none of them and the drill must say FAIL at the snapshot's end.")
CFG_FLAG(collision_probe, "collision_probe", "dev", false, "VOTVCOOP_COLLISION_PROBE",
    "Probe (either peer, default off): logs every primitive component of the local pawn and of each puppet with its collision "
    "flag, object type and responses to PhysicsBody, Pawn, WorldDynamic, WorldStatic and Vehicle, when first seen and two "
    "seconds later; the body-push drill adds the woodchipper's root and, per push, each pawn component against it (the pair's "
    "mutual response, the engine's overlap flag, the distance). Lines start [COLLISION-PROBE]; no verdict reads them.")
CFG_FLAG(copy_lock_off, "copy_lock_off", "dev", false, "VOTVCOOP_COPY_LOCK_OFF",
    "Developer red arm (a client): never set. A copy a drive's row moves is parked, its simulation off, in place of the "
    "body's axis lock, and no part of the base computer is kept locked after an End, so a drill in which the guest takes a "
    "thing under an open row must say FAIL.")
CFG_FLAG(end_trace, "end_trace", "dev", false, "VOTVCOOP_END_TRACE",
    "Measure (either peer, default off): on the receiver of a prop's drive End, for the two ticks after the End put the copy "
    "to sleep, logs whether the body reads awake, its linear and angular velocity and its penetration (the lowest point of "
    "its bounds against the surface a short down-trace finds under it), and about three seconds on where it rests against "
    "the End pose's height. Lines start [END-TRACE]; no verdict reads them.")
CFG_FLAG(open_row_trace, "open_row_trace", "dev", false, "VOTVCOOP_OPEN_ROW_TRACE",
    "Measure (either peer, default off): for every drive row this peer authors and holds open (a client's claim, a host coast), "
    "once a second logs the author's body awake flag (1 awake, 0 asleep, -1 unread) and how far its pose moved since the last "
    "line, to show whether a prop leaning on a pawn stays awake. Lines start [ROW-TRACE]; no verdict reads them.")
CFG_FLAG(body_push_claim_off, "body_push_claim_off", "dev", false, "VOTVCOOP_BODY_PUSH_CLAIM_OFF",
    "Developer red arm of the body-push drill (a client): never set. This client's body push sends no claim, so the push's "
    "drive row is the host's own coast, not the pusher's peer's, and the drill must say FAIL on that row owner at the first "
    "push that touches the prop. The copies' rest is not what fails: the host's coast alone brings them together.")
CFG_ENUM(fireext_drill, "fireext_drill", "dev", "off", "off|carry|short|client|join|runaway|spray|spray_join",
    "VOTVCOOP_FIREEXT_DRILL",
    "Drill (BOTH peers): a wall-mounted fire extinguisher taken off through the use key's own grab "
    "chain. carry: the host carries it a few metres once a client's join is over, and the client runs "
    "the laptop exit's setPropProps on its carried copy once, which the drive must re-latch. short: "
    "the host lets go the moment it holds it, then re-sends the closed hold's pose for a moment, which "
    "every receiver must drop. client: the client carries it and the host watches. join: the host "
    "takes it off while a joiner is still loading. runaway: the host lets go of it and damages it through "
    "its own addDamage, which starts the runaway thrust (turned upside down first, so the thrust flies it); "
    "the client's copy shows the host's thrust (it reads active and the host's charge) and never runs its own; then a "
    "fresh extinguisher stands over the client, the client's copy takes the damage, asks the host, and the host's copy "
    "runs away and the two rest within 1 cm and 1 degree: rig: VERDICT fireext-runaway PASS, FAIL or INVALID. spray: the "
    "client sprays the extinguisher in its hand at a paper it lit and the host's copy of that paper goes out too, then "
    "the host sprays at another and the client's copy goes out; the client's hand and the host's count of its charge "
    "agree: rig: VERDICT fireext-spray PASS, FAIL or INVALID. spray_join: the host sprays and sets an extinguisher "
    "running away before the client is launched (the rig's client-after), and the joiner must show both once its join is "
    "done and show the spray's end: rig: VERDICT fireext-spray-join PASS, FAIL or INVALID. Both peers print every "
    "extinguisher they have and every move of one.")
CFG_INT(fireext_carry_laps, "fireext_carry_laps", "dev", 0, 0, 40, "VOTVCOOP_FIREEXT_CARRY_LAPS",
    "With fireext_drill=carry, on the host: after its first walk the host goes <n> more times between the mount and that walk's "
    "end with the extinguisher in its hand, so that a watching peer has a long carry to measure. After an "
    "odd <n> it lets go at the mount.")
CFG_ENUM(miner_drill, "miner_drill", "dev", "off", "off|use|claim|record|join", "VOTVCOOP_MINER_DRILL",
    "Drill (BOTH peers): a GPU mining rig, each arm ending on rig: VERDICT miner-<arm> PASS, FAIL or INVALID, said by the host. "
    "use: a client uses a GPU on a rig and the host grants it; a forged use with an empty hand is refused and the client's "
    "copy reads the host's count again; a use on a full rig is refused and its GPU is given back beside the client; "
    "a flood of asks, each with a hold behind it, is granted the host's burst of 4. "
    "claim: a client's claim of a rig's points is asked of the host, whose balance is paid. record: a client's forged record "
    "of a rig it did not drop is refused, and the record of a rig it throws lands. join: a rig built before the client joins "
    "shows the host's counts and power on the joiner (the rig's client-after is the host's \"join rig built\" line).")
CFG_FLAG(cleanup_trace, "cleanup_trace", "dev", false, "VOTVCOOP_CLEANUP_TRACE",
    "Developer trace (both peers, default off): each props clean-up call the session runs for a peer that left and for "
    "the session's end is logged as \"cleanup-trace: <phase> <the call>\" before it runs, so two builds that move those "
    "calls between files can be compared by their two lists of lines, which must be equal. It changes no behaviour.")
CFG_FLAG(miner_hold_judge_off, "miner_hold_judge_off", "dev", false, "VOTVCOOP_MINER_HOLD_JUDGE_OFF",
    "Developer red arm of the mining rig drill (host): never set. The host does not ask the hand lane whether the sender holds "
    "the item (no hold read, no use spent), so a use sent with an empty hand is granted and the drill must say FAIL at the "
    "forged use.")
CFG_FLAG(miner_bucket_off, "miner_bucket_off", "dev", false, "VOTVCOOP_MINER_BUCKET_OFF",
    "Developer red arm of the mining rig drill (host): never set. A client's uses and claims have no budget, so a flood of asks "
    "is all granted and the drill must say FAIL at the flood's count.")
CFG_FLAG(miner_drill_plain_gpu, "miner_drill_plain_gpu", "dev", false, "VOTVCOOP_MINER_DRILL_PLAIN_GPU",
    "Developer variant of the mining rig drill's use arm (the CLIENT): never set. Leg 1's GPU is a plain prop_C named miner_gpu, as "
    "a GPU bought from the store or spawned is, not the prop_gpu_C class; the host must still grant the use.")
CFG_FLAG(miner_spend_item_class, "miner_spend_item_class", "dev", false, "VOTVCOOP_MINER_SPEND_ITEM_CLASS",
    "Developer red arm of the mining rig drill's plain GPU leg (the HOST): never set. The host spends a client's use from the "
    "item's own class (prop_gpu_C) instead of the class the hand holds, so a plain prop_C GPU is refused as no hold after the "
    "client's copy took it, and the drill with miner_drill_plain_gpu must say FAIL at leg 1.")
CFG_FLAG(miner_refusal_state_off, "miner_refusal_state_off", "dev", false, "VOTVCOOP_MINER_REFUSAL_STATE_OFF",
    "Developer red arm of the mining rig drill (host): never set. A refused ask is answered but the host's state of the rig is "
    "not sent to the asker, so the asker's copy keeps what its own use or edit did and the drill must say FAIL at that copy.")
CFG_FLAG(miner_claim_ask_off, "miner_claim_ask_off", "dev", false, "VOTVCOOP_MINER_CLAIM_ASK_OFF",
    "Developer red arm of the mining rig drill (client): never set. A client's claim is cancelled and not asked of the host "
    "(it says \"claim: not asked\"), so the host's balance is not paid and the drill must say FAIL there.")
CFG_FLAG(miner_record_gate_off, "miner_record_gate_off", "dev", false, "VOTVCOOP_MINER_RECORD_GATE_OFF",
    "Developer red arm of the mining rig drill (host): never set. The class gate on a client's rig record is not registered, "
    "so a client's forged record lands on the host's rig and the drill must say FAIL at the host's count.")
CFG_FLAG(miner_refund_off, "miner_refund_off", "dev", false, "VOTVCOOP_MINER_REFUND_OFF",
    "Developer red arm of the mining rig drill (host): never set. A use the host refuses is not given back (it says \"is "
    "not refunded (miner_refund_off)\"), so the client's GPU is lost and the drill must say FAIL when the client finds no "
    "new GPU beside it.")
CFG_FLAG(miner_snapshot_off, "miner_snapshot_off", "dev", false, "VOTVCOOP_MINER_SNAPSHOT_OFF",
    "Developer red arm of the mining rig drill (host): never set. The host sends a joiner no rig's state at its ready edge "
    "(it says \"snapshot withheld\"), so the joiner's copy keeps what its record carried and the drill must say FAIL at it.")
CFG_ENUM(dingus_drill, "dingus_drill", "dev", "off", "off|find|pocket|loaded|join|music", "VOTVCOOP_DINGUS_DRILL",
    "Drill (BOTH peers): a dingus (Maxwell) found on one peer is found on every peer, each arm ending on rig: VERDICT dingus "
    "PASS, FAIL or INVALID, said by the host. find: the client grabs a dingus and the host's copy is found, then the host grabs "
    "one and the client's copy is found. pocket: the client grabs a dingus, lets go, holds it and drops it, and the host's copy "
    "born from the drop is found; the host then holds that copy and drops it, and the client's mirror of the host's drop is "
    "found at its bind, its set holding the key only from the host's word; the host does the same with a dingus of its own and "
    "the client's mirror of its drop is found. loaded: a dingus the host's world loads found, held and dropped by the client with no grab, is "
    "found on the host's copy born from the drop. join: a dingus the host found before the client joined, held and dropped by "
    "the host after the join, is found on the joiner's mirror at its bind (the rig's client-after is the host's \"join dingus "
    "found\" line). music: the client turns a dingus's music on, the host turns it off, and the client pets it, each heard on the other.")
CFG_ENUM(dingus_red, "dingus_red", "dev", "off", "off|report|broadcast|birth_mark|bind_mark|birth_seed|snapshot|music", "VOTVCOOP_DINGUS_RED",
    "Developer red arm of the dingus drill (both peers): never set. Each value withholds one effect of the lane, so the arm that "
    "judges it must say FAIL. report: a client sends no report of its find. broadcast: the host sends no DingusFound for a find "
    "made now. birth_mark: the host does not mark a copy born under a found key. bind_mark: a client does not mark a copy it binds "
    "under a found key. birth_seed: the host's birth drain ignores a copy born found. snapshot: the host sends a joiner no key. "
    "music: a client's switch of the music is not asked of the host.")
CFG_ENUM(constraint_join_drill, "constraint_join_drill", "dev", "off", "off|c1|c2|c3", "VOTVCOOP_CONSTRAINT_JOIN_DRILL",
    "Drill (BOTH peers, default off; run with mp.py smoke on a fresh host): every prop a physics constraint ties to a driven "
    "prop gets a drive row of its own. The host builds a nailed set on measured open ground and waits until every drive on it "
    "is closed. c1: a chain of three boxes nailed A-B and B-C, C 250 cm from A (past a body's push); the host carries A 300 cm "
    "away from C and lets go. c2: a pair nailed A-B; the host walks more than 5 m away, the client carries A 300 cm and lets go "
    "(the host judges B's row at the client's let-go), then the client leaves and rejoins and its copies must stand where the "
    "host's rest. c3: a chain of six boxes with constraint_join_drill_cap=2; the host carries A, and the members past the cap "
    "are owed a row. Run with body_push_off set on every arm (the host says INVALID without it). The host says FAIL at the "
    "leader's End when a member never had a row, or its row was opened by anything but the join; the client says PASS when every "
    "member's copy stood at its End pose. rig: VERDICT constraint-join PASS, FAIL or INVALID.")
CFG_ENUM(constraint_join_off, "constraint_join_off", "dev", "off", "off|join|hand|owed", "VOTVCOOP_CONSTRAINT_JOIN_OFF",
    "Developer red arm of the constraint-join drill (host): never set. join: a prop that gets a row owes the props tied to it "
    "nothing, so c1 must say FAIL at the leader's End. hand: the host's own take of a prop and a client's take owe nothing "
    "(a row's own birth still does), so c2 must say FAIL at the client's let-go. owed: a member past the join cap is dropped, "
    "never owed, so c3 must say FAIL at the leader's End.")
CFG_INT(constraint_join_drill_cap, "constraint_join_drill_cap", "dev", 0, 0, 32, "VOTVCOOP_CONSTRAINT_JOIN_DRILL_CAP",
    "Drill knob of the constraint-join drill (host): never set outside it. Above 0, a joined row opens only while fewer props "
    "than this coast (the join's own cap, in place of the drive's maximum less the let-go reserve), so a short chain reaches "
    "the cap. 0 leaves the cap as built.")
CFG_ENUM(kdress_drill, "kdress_drill", "dev", "off", "off|puton|takeoff|pat|born|join", "VOTVCOOP_KDRESS_DRILL",
    "Drill (BOTH peers): an Omega's outfit and its pat. The host says rig: VERDICT kdress PASS, FAIL or INVALID. The host "
    "spawns the targets near the client's puppet; a FAIL is said where it is decided and nothing after it runs; a bound says "
    "INVALID. puton: the client holds the glasses and puts them on an Omega through the player's own use; the host's copy "
    "wears them once its commit is taken. takeoff: the host dresses an Omega, the client takes the glasses off through "
    "upgradeTake; both copies lack them and one glasses item stands beside the Omega on both peers. pat: the client pats an "
    "Omega and the host's copy plays the pat montage; the host pats and the client's copy plays it. born: the host spawns an "
    "Omega and dresses it in the same tick; the client's copy wears the row at its bind, told by the updateDrip send. join: "
    "the host dresses an Omega, "
    "takes the row off after the joiner's capture and before its world-ready; the joiner's copy lacks it after the host's "
    "join send (run it with the rig's client-after set to the host's [KDRESS] [H] J dressed line).")
CFG_ENUM(kdress_red, "kdress_red", "dev", "off", "off|apply|ask|pat|snapshot", "VOTVCOOP_KDRESS_RED",
    "Developer red arm of the Omega outfit drill (both peers): never set. Each value withholds one effect of the lane, so "
    "the arm that judges it must say FAIL. apply: the host writes no row at a put-on's commit (arm puton). ask: a client's "
    "take-off cancels and asks nothing (arm takeoff). pat: the host sends no pat to a client (arm pat). snapshot: "
    "the host sends a joiner no outfit (arm join).")
CFG_ENUM(bucket_drill, "bucket_drill", "dev", "off", "off|soap|dip|mix|trowel|transfer|pin|visuals|ctick|drop|join|mop|alc|brew",
    "VOTVCOOP_BUCKET_DRILL",
    "Drill (BOTH peers): a water bucket's, a concrete bucket's and a cement bag's state is the host's. The host says rig: "
    "VERDICT bucket_<arm> PASS, FAIL or INVALID; a FAIL is said where it is decided and nothing after it runs; a bound says "
    "INVALID. The host fills buckets on the water, carries each and sets it down before the client's puppet by the game's own "
    "place; the client holds the item and runs the verb as a player does, and the peers pace each other with drill_chat lines. "
    "soap: a soap on a bucket. dip: a sponge in a bucket, the water branch then the soap branch. mix: a cement bag on a bucket. "
    "trowel: a trowel in a concrete bucket to its last unit. transfer: a unit between two bags, both directions. pin: a client "
    "copy dipped by our own call is put back to the host's water at its next tick. visuals: a client copy's drawn water reaches "
    "the host's after a dip. ctick: a client's concrete bucket copy never runs its own tick. drop: a client's held bucket "
    "reaches the host in its drop's record, and a forged record is refused. join: the host soaps a bucket and dries a concrete "
    "bucket before the client joins; the joiner's copies match after the host's join send (run it with the rig's client-after "
    "set to the host's bucket_drill join STAGED line). mop: the base's mop bucket is told like a plain one. alc: a client copy's "
    "deleteAlc is refused. brew: its own run of about ten minutes, the host's brew reaches the client and a jar is filled from it.")
CFG_ENUM(bucket_red, "bucket_red", "dev", "off", "off|apply|pin|tick|ctick|gate|snapshot|exact|alc|judge|dip|level|debt", "VOTVCOOP_BUCKET_RED",
    "Developer red arm of the bucket drill (both peers): never set. Each value withholds one effect of the lane, so the arm that "
    "judges it must say FAIL. apply: the host writes nothing at a family's commit (arms soap, dip, mix, trowel, transfer, brew). "
    "pin: a client copy's water is not put back to the host's at its tick, and a lowering row leaves the drawn level (arm pin, "
    "bucket_fill_drill). tick: a client's plain bucket copy has its "
    "own tick refused (arm visuals). ctick: a client's concrete bucket copy runs its own tick (arm ctick). gate: a client's drop "
    "record for a bucket is taken without the gate (arm drop). snapshot: the host sends a joiner no bucket row (arm join). exact: "
    "the host sends rows for the plain bucket class alone, not the mop bucket under it (arm mop). alc: a client copy's deleteAlc "
    "is not refused (arm alc). judge: a family's own check on the host is skipped (the hostile arm bucket_ask). "
    "dip: a replayed dip's own drop stays on the client's copy until its next tick (arm dip). level: water a client's carried "
    "bucket loses on its own is not asked of the host (bucket_fill_drill). debt: the host spawns no pour blob ahead of the fall "
    "that owes it (the host; bucket_fill_drill=pour).")
CFG_FLAG(disc_take_drill, "disc_take_drill", "dev", false, "VOTVCOOP_DISC_TAKE_DRILL",
    "Drill (BOTH peers; one client): a disc gripped before its files arrive keeps them in the pocket. The host stands a blank disc "
    "and names it; the client grips its copy; the host then writes three rows, whose record waits for the grip; the client pockets "
    "the disc and says how many rows its inventory holds. rig: VERDICT disc_take PASS on three, FAIL on fewer, INVALID when the "
    "scene could not be made. Red: disc_take_red (client).")
CFG_FLAG(disc_take_red, "disc_take_red", "dev", false, "VOTVCOOP_DISC_TAKE_RED",
    "Developer red arm of the disc take drill (the CLIENT): never set. A record that waits for a grip is not written before the "
    "take, so the drill must say FAIL.")
CFG_ENUM(bucket_fill_drill, "bucket_fill_drill", "dev", "off", "off|on|pour", "VOTVCOOP_BUCKET_FILL_DRILL",
    "Drill (BOTH peers; one client): the water of a client's carried bucket is one with the host's. The host sends the client to "
    "a floor by unfrozen water and stands an empty bucket; the client dips it and lifts it out. on: it rolls it until half is left, "
    "then the host takes 3 cm from it; PASS when both copies agree after each and the take falls once, FAIL when they do not or "
    "the host spawned none of the pour's blobs or refused one. pour: it pours the bucket out without stopping and holds each ask "
    "for a fall until six blobs have gone, as on a slow link; FAIL at the first blob the host refuses, INVALID when none came "
    "ahead of its fall, else PASS. The host says rig: VERDICT bucket_fill, INVALID too when a step could not be made or a wait "
    "ended on no event. Reds: bucket_red=pin and level (on, the client), bucket_red=debt (pour, the host).")
CFG_FLAG(craft_ask_off, "craft_ask_off", "dev", false, "VOTVCOOP_CRAFT_ASK_OFF",
    "Developer red arm of the craft drill (the CLIENT): never set. A client's craft at a workbench is not cancelled and "
    "not asked of the host, so it runs on the client's copy alone and the host runs no craft for it: the drill must say FAIL "
    "(the host ran no craft for the client).")
CFG_FLAG(craft_recipe_live_off, "craft_recipe_live_off", "dev", false, "VOTVCOOP_CRAFT_RECIPE_LIVE_OFF",
    "Developer red arm of the craft drill (the HOST): never set. A recipe the host's save learns is sent to no client at "
    "that moment, so the asker's save lacks it and the drill must say FAIL (the save lacks the recipe).")
CFG_FLAG(craft_recipe_join_off, "craft_recipe_join_off", "dev", false, "VOTVCOOP_CRAFT_RECIPE_JOIN_OFF",
    "Developer red arm of the craft drill (the HOST): never set. The host's world-ready replay leaves out every learned "
    "recipe, so a recipe the host learned while a joiner loaded never reaches it and the drill's join mode must say FAIL "
    "(the save lacks the recipe).")
CFG_FLAG(craft_bench_kinds_off, "craft_bench_kinds_off", "dev", false, "VOTVCOOP_CRAFT_BENCH_KINDS_OFF",
    "Developer red arm of the craft drill's kind mode (BOTH peers): never set. Only prop_workbench_C itself is a bench, not "
    "its kinds (the portable bench, the cutting board), so a client's craft at a portable bench cannot be named to the host "
    "and the drill must say FAIL (the host ran no craft for the client).")
CFG_ENUM(craft_drill, "craft_drill", "dev", "off", "off|craft|join|kind", "VOTVCOOP_CRAFT_DRILL",
    "Drill (BOTH peers, the same value; one client, a fresh host world): a client's craft at a workbench is the host's. The "
    "host stands a workbench with an iron ingot in its box and waits for the client's puppet beside it (the client's director "
    "walks it); the client picks ironIngotScrap at its mirror of the bench. craft: the host says rig: VERDICT craft FAIL (the "
    "host ran no craft for the client) or INVALID (the host refused the ask, or a wait ended on no event); the client says PASS "
    "(the craft ran on the host and reached this client) when its mirrors settled and its save holds the recipe, FAIL (the save "
    "lacks the recipe) when it does not. Reds: craft_ask_off (client) and craft_recipe_live_off (host). join (run it with the "
    "rig's rejoin): the client of life 1 judges only the craft's mirrors and logs [CRAFT-DRILL] client join life 1 DONE; in "
    "life 2 the host crafts cementToPaper while the new client is connected and not yet world-ready, and the joiner says "
    "INVALID (the save carried the recipe: the craft came before the capture) when its loaded save already holds it, else, "
    "once the host says its world is whole, PASS (the world-ready replay taught the joiner the host's recipe) or FAIL (the "
    "save lacks the recipe). Its red is craft_recipe_join_off (host). kind: craft's arm at a portable bench "
    "(prop_workbench_portable_C, a prop_workbench_C kind), with craft's verdicts; its red is craft_bench_kinds_off.")
