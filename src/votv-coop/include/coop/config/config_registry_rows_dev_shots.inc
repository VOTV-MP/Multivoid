// coop/config/config_registry_rows_dev_shots.inc -- the [dev] rows of the shot mechanism (coop/shots): the red arms of the
// host's judge and of the receive boundary. Included by config_registry_rows_dev_siblings.inc after its other rows, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(shots_refused_key_off, "shots_refused_key_off", "dev", false, "VOTVCOOP_SHOTS_REFUSED_KEY_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. A shot the judge refused still counts as a judged "
    "one when a later ShotHit names its number, so a client's hit on a shot it had no gun for is applied and the drill's "
    "refused-key arm must say FAIL at the entry applied.")
CFG_FLAG(shots_holder_off, "shots_holder_off", "dev", false, "VOTVCOOP_SHOTS_HOLDER_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The judge does not ask whether the shooter held "
    "the row's gun, so a report with no gun in the hand is judged and the drill's holder arm must say FAIL at the judged "
    "line.")
CFG_FLAG(shots_hitsleft_off, "shots_hitsleft_off", "dev", false, "VOTVCOOP_SHOTS_HITSLEFT_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The judge does not count a shot's hits against the "
    "row's total, so two shotgun entries of 20 each (each under the boundary's 24) are both applied and the drill's "
    "hits-left arm must say FAIL at the second entry applied.")
CFG_FLAG(shots_impact_bound_off, "shots_impact_bound_off", "dev", false, "VOTVCOOP_SHOTS_IMPACT_BOUND_OFF",
    "Developer red arm of the shots drill: set on the HOST, never in play. The receive boundary does not bound a hit "
    "entry's impulse by 1e7 (a part that is not a number is still refused), so an entry of 1e9 reaches the judge and the "
    "drill's impact arm must say FAIL at the entry applied.")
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
