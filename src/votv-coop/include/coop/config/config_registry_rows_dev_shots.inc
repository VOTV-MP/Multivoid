// coop/config/config_registry_rows_dev_shots.inc -- the [dev] rows of the shot mechanism (coop/shots): the shots drill's row
// and the red arms of the host's judge, the cue, the show and the receive boundary. Included by
// config_registry_rows_dev_siblings.inc after its other rows, so each row keeps its place in every expansion of the list.
// The entry forms are config_registry_rows.inc's.

CFG_FLAG(shots_refused_key_off, "shots_refused_key_off", "dev", false, "VOTVCOOP_SHOTS_REFUSED_KEY_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. A shot the judge refused still counts as a judged "
    "one when a later ShotHit names its number, so a client's hit on a shot it had no gun for is applied and the drill's "
    "forged_key arm must say 'FAIL host arm=forged_key the host applied 1 entry(ies) of a shot that allows 0'.")
CFG_FLAG(shots_holder_off, "shots_holder_off", "dev", false, "VOTVCOOP_SHOTS_HOLDER_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The judge does not ask whether the shooter held "
    "the row's gun, so a report with no gun in the hand is judged and the drill's not_holder arm must say FAIL at the "
    "judged report.")
CFG_FLAG(shots_hitsleft_off, "shots_hitsleft_off", "dev", false, "VOTVCOOP_SHOTS_HITSLEFT_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The judge does not count a shot's hits against the "
    "row's total, so the pistol shot's second entry (the pistol counts one hit a shot) is applied too and the drill's "
    "extra_hits arm must say 'FAIL host arm=extra_hits the host applied 2 entry(ies) of a shot that allows 1'.")
CFG_FLAG(shots_impact_bound_off, "shots_impact_bound_off", "dev", false, "VOTVCOOP_SHOTS_IMPACT_BOUND_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The receive boundary does not bound a hit "
    "entry's impulse by 1e7 (a part that is not a number is still refused), so a report whose entry carries 1e9 reaches the "
    "judge and the drill's impact_over arm must say FAIL at the judged report.")
CFG_FLAG(shots_blast_spent_off, "shots_blast_spent_off", "dev", false, "VOTVCOOP_SHOTS_BLAST_SPENT_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. A shot whose blast already happened is not "
    "marked spent, so a second blast request that names the same rocket is performed again and the drill's blast-spent "
    "arm must say FAIL at the second blast accepted.")
CFG_FLAG(shots_cue_off, "shots_cue_off", "dev", false, "VOTVCOOP_SHOTS_CUE_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The host sends no ShotCue for a shot it judged or "
    "fired and shows none itself, so a watcher never sees the shot. The host's DONE line then says cue=off and the "
    "watcher must say '[SHOTS-DRILL] FAIL watcher arm=<arm> cue NOT played: the host says cue=off (no ShotCue was sent), "
    "nothing was shown'; the host itself says nothing against it.")
CFG_FLAG(shots_show_kinematic_off, "shots_show_kinematic_off", "dev", false, "VOTVCOOP_SHOTS_SHOW_KINEMATIC_OFF",
    "Developer red arm of the shots drill: set on the peer that SHOWS the shot, never in play. A show copy of a rocket or a "
    "bolt keeps its tick, its physics and its collision, and is not moved by the lane, so its own Blueprint runs on it "
    "and the watcher must say '[SHOTS-DRILL] FAIL watcher arm=<crossbow|rpg|join> a show copy's own Blueprint ticked (<n>): "
    "the copy was not made inert'.")
CFG_FLAG(shots_fireball_body_off, "shots_fireball_body_off", "dev", false, "VOTVCOOP_SHOTS_FIREBALL_BODY_OFF",
    "Developer red arm of the shots drill: set on the SHOOTER, never in play. The fireball gun's own fire body is not "
    "watched, so its fireball is no numbered shot and nothing is reported, and the drill's "
    "fireball arm must say '[SHOTS-DRILL] FAIL shooter arm=fireball the gun fired (ammo <a> to <b>) and no fire body "
    "opened'.")
CFG_FLAG(shots_hosted_cancel_off, "shots_hosted_cancel_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_CANCEL_OFF",
    "Developer red arm of the shots drill: set on the SHOOTER, never in play. A client's fire body of a cancel row (the "
    "kavotia, Igetis and doohickey guns) is not cancelled, so its shot actor is made on the client too, and the drill's "
    "kavotia arm must say '[SHOTS-DRILL] FAIL shooter arm=kavotia a hosted shot was made on this client (1)'.")
CFG_FLAG(shots_beam_off, "shots_beam_off", "dev", false, "VOTVCOOP_SHOTS_BEAM_OFF",
    "Developer red arm of the shots drill: set on BOTH clients, never in play. The kavotia's and the Igetis's beam is not drawn: "
    "not on a client shooter's own gun, whose fire body that drew it is cancelled, nor on the shooter's hand mirror on a "
    "watcher, and the drill's kavotia and igetis arms must say FAIL (the shooter drew 0 beams; 0 beams on the mirror).")
CFG_FLAG(shots_hosted_dissolve_off, "shots_hosted_dissolve_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_DISSOLVE_OFF",
    "Developer red arm of the shots drill: set on the SHOOTER, never in play. The Erie hold's drag-off born in a client's "
    "own hit is kept, so it stands on the client beside the host's, and the drill's erie arm must say '[SHOTS-DRILL] FAIL "
    "shooter arm=erie a hosted shot was made on this client (1)'.")
CFG_FLAG(shots_hosted_dissolve_early, "shots_hosted_dissolve_early", "dev", false, "VOTVCOOP_SHOTS_HOSTED_DISSOLVE_EARLY",
    "Developer red arm of the shots drill: set on the SHOOTER, never in play. The Erie hold's drag-off born in a client's "
    "own hit is dissolved at its birth, as before the host's confirm existed, instead of when the host's cue for the shot "
    "arrives, so a shot the host refuses would be lost, and the drill's erie arm must say '[SHOTS-DRILL] FAIL shooter "
    "arm=erie a shot's local body was dissolved before the host's cue (1)'.")
CFG_FLAG(shots_hosted_family_off, "shots_hosted_family_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_FAMILY_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. A shot actor the host made for a judged report is no "
    "caller the player damage lane delivers (as before it was one), so its hit on a client's puppet is refused and sent "
    "nowhere, and the drill's hosted_hit arm must say '[SHOTS-DRILL] FAIL watcher arm=hosted_hit no hit reached this player'.")
CFG_FLAG(shots_fireball_enrol_off, "shots_fireball_enrol_off", "dev", false, "VOTVCOOP_SHOTS_FIREBALL_ENROL_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. fireball_C is off the world-actor lane's allowlist, "
    "so the host's fireball is made and never enrolled, no mirror reaches a watcher, and the drill's fireball arm must say "
    "'[SHOTS-DRILL] FAIL host arm=fireball made 1 hosted shot(s) and enrolled 0 on the world-actor lane'.")
CFG_FLAG(shots_hosted_hold_visible, "shots_hosted_hold_visible", "dev", false, "VOTVCOOP_SHOTS_HOSTED_HOLD_VISIBLE",
    "Developer red arm of the shots drill: set on the SHOOTER, never in play. A dissolve row's local body held for the host's "
    "confirm is left as the game made it, visible and ticking, and the drill's fireball arm must say '[SHOTS-DRILL] FAIL "
    "shooter arm=fireball 0 of 1 held bodies were hidden and tickless'.")
CFG_FLAG(shots_hosted_confirm_off, "shots_hosted_confirm_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_CONFIRM_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. A judged dissolve row's cue is not sent to its "
    "shooter, so the shooter's held body is never confirmed and ends at its row's lifetime bound, and the drill's fireball "
    "arm must say '[SHOTS-DRILL] FAIL shooter arm=fireball a held body expired for want of the host's confirm (1)'.")
CFG_FLAG(shots_hosted_ready_off, "shots_hosted_ready_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_READY_OFF",
    "Developer arm of the shots drill: set on the SHOOTER, never in play. The client is never READY for the host to judge its "
    "shots (its own world-ready and joined are not taken), so a hosted row's body is not cancelled, held or cut and nothing is "
    "reported: the shot plays as the game made it. The drill's hosted_noready arm passes on it; without it the report is judged "
    "and that arm FAILs on 'judged 1 and made 1 shot(s) of a shooter that was not ready'.")
CFG_FLAG(shots_hosted_reach_off, "shots_hosted_reach_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_REACH_OFF",
    "Developer red arm of the shots drill: set on the SHOOTER, never in play. The sonic gun's overlap runs on a client, so "
    "its blast pushes the client's copies of the host's props, and the drill's sonic arm must say '[SHOTS-DRILL] FAIL "
    "shooter arm=sonic the blast's overlap ran on this client (1)'.")
CFG_FLAG(shots_hosted_make_off, "shots_hosted_make_off", "dev", false, "VOTVCOOP_SHOTS_HOSTED_MAKE_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. A judged hosted shot is cued and not made, so "
    "the drill's kavotia, igetis, doohickey, sonic and erie arms must say '[SHOTS-DRILL] FAIL host arm=<arm> judged 1 "
    "hosted shot(s) and made 0'.")
CFG_FLAG(shots_effect_refuse_off, "shots_effect_refuse_off", "dev", false, "VOTVCOOP_SHOTS_EFFECT_REFUSE_OFF",
    "Developer red arm of the effect rows (a CLIENT): never set. The refusal of an effect row item's own add of its component "
    "(and of the cookinator's cook) lets it run, so the effect is made on the client's machine too and the drill's hosted_zerog, "
    "hosted_disint and hosted_cook arms must say FAIL (the refusal counter stood still).")
CFG_FLAG(shots_effect_apply_off, "shots_effect_apply_off", "dev", false, "VOTVCOOP_SHOTS_EFFECT_APPLY_OFF",
    "Developer red arm of the effect rows (the HOST): never set. A judged effect report is cued and its effect is not made, so "
    "the drill's hosted_zerog, hosted_disint and hosted_cook arms must say FAIL (the host's box carries no component, the food "
    "is not cooked).")
CFG_ENUM(shots_drill, "shots_drill", "dev", "off",
    "off|pistol|crossbow|rpg|shotgun|sticky|not_holder|impact_over|join|forged_key|extra_hits|flare|fireball|kavotia|igetis|doohickey"
    "|sonic|erie|hosted_forged|plunger|hosted_rate|hosted_hit|hosted_dir|hosted_wall|hosted_noready|hosted_cook|hosted_zerog|hosted_disint|hosted_effect_dir",
    "VOTVCOOP_SHOTS_DRILL",
    "Drill, the shot mechanism's arms, on THREE peers (--observer): the host, the client in slot 1 that shoots and the client "
    "in slot 2 that watches. Set on every peer; each reads its role from its slot. The host holds the gamemode's gun rule and "
    "says it is ready in the lobby chat; the shooter holds its own and fires its gun once the host has (the pistol three "
    "times, one a press) at a spot about 15 m ahead (the rpg at the ground 20 m ahead). Once its last fire body has closed "
    "and its outbox is empty the shooter says '[SHOTS-DRILL] shooter done arm=<arm> shots=<n> sent=<reports sent>'. The host "
    "decides at that line, not at the first shot: it says DONE PASS once every shot (the pistol 3, the others 1) was judged "
    "with no refusal and each cued (the rpg: and its blast accepted once and SPENT sent, with no rocket of the host's own "
    "beside the client's); an excess is a FAIL at once. The watcher decides at the host's DONE line and says DONE PASS once "
    "every cue was shown (a trace row: the muzzle flash on the shooter's mirror, once a shot; the crossbow and the rpg: a "
    "copy of the right class a shot, then its end by spent, impact or life; the sticky: no copy), and FAILs at once on a "
    "show beyond the shots or a copy that could not be made. flare is the flare gun, which the table has no row for: its "
    "flare is a prop the gun's own bullet function spawns, so it crosses as a player's birth; the host says DONE PASS at "
    "the flare birth it accepts of the shooter and the watcher at the flare prop's appearing in its world. fireball is the fireball gun fired level 15 m ahead, a hosted row: the host makes its fireball_C, a world actor the watcher must see as a mirror in flight, and its own blast, a native explosion, must be captured on the host and applied on the watcher; the shooter's own fireball is dissolved at the host's confirm. "
    "The hosted arms are the shots only the host makes "
    "(coop/shots/shot_hosted.h): kavotia, igetis and doohickey (the gun's own fire is cancelled on the shooter; the kavotia's and the Igetis's beam drawn once a shot on the shooter's gun and on every watcher's mirror of it), sonic (the "
    "host stages a box 2 m ahead of the shooter, whose blast the host makes and which must push it) and erie (the evil "
    "Erie hold set one hit short of its drag-off, then hit at its holder: the drag-off born on the shooter is dissolved). "
    "The host says DONE PASS once each shot is judged, cued and made by the host; the shooter FAILs at once on a hosted "
    "shot made on its own machine; the watcher passes at the host's DONE on one cue a shot (erie: on the drag-off's mirror "
    "having stood here; it flies until it lands, then is the game's own plush). hosted_forged reports the hold's drag-off from an empty hand: refused 'gun not held', nothing made. "
    "hosted_rate reports it three times, one more than its bucket holds: the third is refused 'rate'. hosted_dir and hosted_wall forge a kavotia report whose aim is reversed or whose origin lies behind the floor: "
    "refused 'not facing' and 'no sight'. hosted_noready fires the kavotia gun with shots_hosted_ready_off on the shooter: the shot "
    "plays there, nothing is reported, the host judges nothing. hosted_hit fires the "
    "kavotia gun at the watcher's own player (the victim, with no invincibility held): its own machine must apply exactly one "
    "hit of the host-made shot and its health must fall, '[SHOTS-DRILL] watcher DONE PASS arm=hosted_hit'. "
    "plunger is a plunger thrown level 15 m ahead: the host flies its projectile, and the watcher passes on the plunger it "
    "left where it landed standing here. "
    "The "
    "judge's reds forge a report the host must refuse: not_holder (the shooter holds nothing and reports a sticky launcher's "
    "shot: refused as 'gun not held') and impact_over (the shooter holds the pistol and reports a shot of it whose entry "
    "carries an impulse of 1e9: refused by the receive boundary); the host says DONE PASS on that refusal and FAIL when "
    "the report is judged, and the watcher must see nothing. join is the crossbow shot twice, with a new watcher joined "
    "between the shots (mp.py --rejoin --rejoin-role client2): the second watcher must show exactly the second shot, one "
    "copy. It is a regression guard and has no red: no mechanism sends a past cue to a joiner, so there is no rule to turn "
    "off that would make it fail. forged_key and extra_hits strike a real target: the host spawns a zombie before its "
    "ready line and the shooter finds its mirror and aims at it. forged_key reports a pistol shot with no gun held "
    "(refused 'gun not held') and names "
    "that shot in a ShotHit with one entry against the zombie, which the host must refuse as 'shot refused'; extra_hits "
    "holds the pistol and reports one shot with two entries against it, of which the host must apply one and refuse the "
    "other as 'hits over the shot'. Both are decided at the host's entry counters. Lines are tagged [SHOTS-DRILL]; a "
    "FAIL is '[SHOTS-DRILL] FAIL <role>', an unjudged bound 'ABANDONED INVALID'. "
    "hosted_cook, hosted_zerog and hosted_disint are the effect rows (coop/shots/shot_effect.h): the shooter uses the item once at a target the host staged (a raw patty, a box); its own effect is refused by what the call means and the host makes it. hosted_zerog's watcher must take the look and hold no component; hosted_effect_dir reports the zero-g row with its aim reversed (refused 'not facing'). Reds: shots_effect_refuse_off (the shooter's own effect runs), shots_effect_apply_off (the host makes none). "
    "The reds are the shots_* rows of this file.")

CFG_STRING(rpg_guidance_drill, "rpg_guidance_drill", "dev", "", "VOTVCOOP_RPG_GUIDANCE_DRILL", false,
    "RPG drill (BOTH peers; the host says the verdict `rig: VERDICT rpg-flight`): flight compares the real launcher and "
    "its displayed copy across a join held in flight, then the laser. PASS once the guest's copy's laser went off after it "
    "moved; FAIL or INVALID with the failing check; INVALID 'step <name> waited past 180 s'. red leaves a received pose "
    "unapplied (FAIL 'rocket transform'). manual equips a loaded launcher on each peer and says no verdict.")
CFG_STRING(rpg_hardening_drill, "rpg_hardening_drill", "dev", "", "VOTVCOOP_RPG_HARDENING_DRILL", false,
    "RPG fault drill (BOTH peers), a comma list of arms run in order, each on its own peer. Host: registry_capacity, "
    "malformed, envelope, pose_step. Client: copy_capacity, replay_order, recovery, copy_flags, backoff, aim_dirty, "
    "aim_flags, rotation, occupant. Both: laser_reach (the client sends forged laser points, the host judges). Each "
    "arm logs '[RPG-HARDENING] PASS|FAIL|INVALID arm=<arm>'; the host says the one verdict `rig: VERDICT "
    "rpg-hardening`: PASS 'every arm passed (N)', else the first arm that did not pass ends it, FAIL or INVALID naming "
    "it; INVALID 'arms still owed after 180 s' with their names.")
CFG_FLAG(rpg_hardening_red, "rpg_hardening_red", "dev", false, "VOTVCOOP_RPG_HARDENING_RED",
    "Both peers: each listed arm, while it runs, runs with its own guard off (aim_flags: SetAimPoint makes no Activate "
    "call; laser_reach: the host takes every point). Every arm must fail: the verdict is then FAIL 'every arm failed "
    "(N)', and INVALID naming the first arm that passed or could not be measured.")
