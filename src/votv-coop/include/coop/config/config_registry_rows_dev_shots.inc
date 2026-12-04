// coop/config/config_registry_rows_dev_shots.inc -- the [dev] rows of the shot mechanism (coop/shots): the shots drill's row and
// the red arms of the host's judge, the cue, the show and the receive boundary. Included by config_registry_rows_dev_siblings.inc after its other rows, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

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
    "fired and shows none itself, so a watcher never sees the shot and the drill's cue arm must say FAIL at the cue "
    "received line.")
CFG_FLAG(shots_show_kinematic_off, "shots_show_kinematic_off", "dev", false, "VOTVCOOP_SHOTS_SHOW_KINEMATIC_OFF",
    "Developer red arm of the shots drill: set on the peer that SHOWS the shot, never in play. A show copy of a rocket or a "
    "bolt keeps its tick, its physics and its collision, and is not moved by the lane, so its own Blueprint runs on it "
    "and the drill's kinematic arm must say FAIL at the show copy ticked line.")
CFG_ENUM(shots_drill, "shots_drill", "dev", "off", "off|pistol|crossbow|rpg|shotgun|sticky|not_holder|impact_over|join|forged_key|extra_hits",
    "VOTVCOOP_SHOTS_DRILL",
    "Drill, the shot mechanism's arms, on THREE peers (--observer): the host, the client in slot 1 that shoots and the client "
    "in slot 2 that watches. Set on every peer; each reads its role from its slot. The host holds the gamemode's gun rule and "
    "says it is ready in the lobby chat; the shooter holds its own and fires its gun once the host has (the pistol three "
    "times, one a press) at a spot about 15 m ahead (the rpg at the ground 20 m ahead). The host says DONE PASS once the "
    "shot was judged with no refusal and its cue sent (the rpg: and its blast accepted and SPENT sent; the sticky: judged "
    "once); the watcher says DONE PASS once the cue was shown (a trace row: the muzzle flash on the shooter's mirror; the "
    "crossbow and the rpg: a copy of the right class, then its end by spent, impact or life; the sticky: no copy). The "
    "judge's reds forge a report the host must refuse: not_holder (the shooter holds nothing and reports a sticky launcher's "
    "shot: refused as 'gun not held') and impact_over (the shooter holds the pistol and reports a shot of it whose entry "
    "carries an impulse of 1e9: refused by the receive boundary); the host says DONE PASS on that refusal and FAIL when "
    "the report is judged, and the watcher must see nothing. join is the crossbow shot twice, with a new watcher joined "
    "between the shots (mp.py --rejoin --rejoin-role client2): the second watcher must show exactly the second shot, one "
    "copy. forged_key and extra_hits strike a real target: the host spawns a zombie before its ready line and the shooter "
    "finds its mirror and aims at it. forged_key reports a pistol shot with no gun held (refused 'gun not held') and names "
    "that shot in a ShotHit with one entry against the zombie, which the host must refuse as 'shot refused'; extra_hits "
    "holds the pistol and reports one shot with two entries against it, of which the host must apply one and refuse the "
    "other as 'hits over the shot'. Both are decided at the host's entry counters. Lines are tagged [SHOTS-DRILL]; a FAIL is '[SHOTS-DRILL] FAIL <role>', an unjudged bound 'ABANDONED INVALID'. "
    "The reds are the shots_* rows of this file.")
