// coop/config/config_registry_rows_dev_seams.inc -- the [dev] rows of the seams drill: its switch and its red arm. Included by
// config_registry_rows.inc after the item-spawn rows. The entry forms are config_registry_rows.inc's.

CFG_FLAG(seams_drill, "seams_drill", "dev", false, "VOTVCOOP_SEAMS_DRILL",
    "Drill (BOTH peers, default off; mp.py smoke --host-fresh on a fresh game, with --rejoin and --rejoin-env "
    "VOTVCOOP_SEAMS_DRILL_REJOIN=1): the five announces of the held-item lane, each counted by its own subscriber and judged "
    "against the client's own acts at its done line of each step. The client takes a trowel into its hand (a judged destroy of the "
    "hold family), drops it (an accepted birth of its key), takes it again, pockets a second trowel (the pocket family; its "
    "grab chain throws the first trowel from the hand, a second birth of that key), eats a food's last use and a snack to its last use "
    "(the use family twice); a stored profile must have arrived by the drop and the store's world change must have been "
    "announced once. Then the client leaves and rejoins (--rejoin-marker \"[ACT-DRILL] CLIENT LIFE DONE\"): at its first line "
    "the slot's departure must have been announced once with the client's GUID, and a profile of the rejoined client must "
    "arrive. Every count is exact. Verdict: 'rig: VERDICT act-seams PASS|FAIL|INVALID'. Red: seams_red.")
CFG_ENUM(seams_red, "seams_red", "dev", "off", "off|commit|profile|world|drop|slotend", "VOTVCOOP_SEAMS_RED",
    "Developer red arm of the seams drill (HOST): never set. Each token makes the host skip that one announce and nothing else: "
    "commit the pair of a judged destroy (the destroy still runs), profile the received profile, world the store's world change, "
    "drop the accepted birth, slotend the slot's departure. The drill must say FAIL at the first step line whose expected count "
    "of that signal is short or over (take A for commit, profile and world; drop A for drop; the rejoined client's first line "
    "for slotend).")
