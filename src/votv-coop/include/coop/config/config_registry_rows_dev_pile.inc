// coop/config/config_registry_rows_dev_pile.inc -- the [dev] rows of the pile drills.
// Included by config_registry_rows_dev.inc after the coffee rows, before the ATV rows, as _dev_octa.inc is. The entry
// forms are config_registry_rows.inc's.

CFG_ENUM(pile_defer_drill, "pile_defer_drill", "dev", "off", "off|check|giveup", "VOTVCOOP_PILE_DEFER_DRILL",
    "Drill (BOTH peers, the same value; run it on a fresh host world that rehosts, with one client): the joiner counts "
    "every pile whose bind was deferred to the quiescence sweep, reads bind_wait's tallies and, 20 s after its "
    "snapshot completes, sends the host the pose of every trash element it has bound. The host compares each with its "
    "own (a pile at rest within 2 cm and 2 deg; a moving one is listed, not judged) and names any pile the joiner "
    "lacks. check: nothing is steered; the verdict is each peer's DONE line or a FAIL line, both tagged [PILE-DEFER]. "
    "giveup: with pile_late_load=1 the joiner's kept-aside clump is destroyed once its row defers, to stand in for a "
    "native that never loaded; the sweep must give up on it, its held converts must replay unbound, and the pile must "
    "materialise at the host's pose.")

CFG_INT(pile_late_load, "pile_late_load", "dev", 0, 0, 1, "VOTVCOOP_PILE_LATE_LOAD",
    "Drill seam (the joining client, with pile_defer_drill=check|giveup on both peers): 1 keeps the first save-loaded "
    "clump the join's load catch holds 200 cm aside from its saved pose, an artificial late load, so its row defers "
    "to the sweep. Once it has deferred, check puts the clump back at its saved pose (the sweep must bind it) and "
    "giveup destroys it as a native that never loaded (the sweep must give up). One clump per session; nothing "
    "happens with pile_defer_drill=off. 0 = the join's natives load where the save put them.")

CFG_INT(trash_hold_red, "trash_hold_red", "dev", 0, 0, 1, "VOTVCOOP_TRASH_HOLD_RED",
    "Drill red (the joining client, with pile_defer_drill=check on both peers): 1 turns the join's load catch off, so "
    "a save-loaded clump in flight is no longer held at its saved pose and settles off its key again; the drill must "
    "then FAIL on orphans. 0 = the catch holds as designed.")

CFG_FLAG(sweep_bound_count_off, "sweep_bound_count_off", "dev", false, "VOTVCOOP_SWEEP_BOUND_COUNT_OFF",
    "Drill red (the joining client, with pile_orphan_drill=1 on both peers): 1 stops the join sweep counting a bound "
    "mirror native as claimed for its class and as part of the universe its >50% valve measures, so the completeness "
    "floor keeps the chip pile the host no longer has and the drill must FAIL on it. 0 = a bound native counts, as designed.")

CFG_FLAG(sweep_fresh_universe_off, "sweep_fresh_universe_off", "dev", false, "VOTVCOOP_SWEEP_FRESH_UNIVERSE_OFF",
    "Drill red (the joining client, with pile_orphan_drill=1 on both peers): 1 stops the join sweep walking the "
    "native piles and clumps no host eid owns, so nothing finds an orphan and the drill must FAIL on the pile and the "
    "clump the host no longer has. 0 = the sweep walks them, as designed.")

CFG_FLAG(pile_orphan_drill, "pile_orphan_drill", "dev", false, "VOTVCOOP_PILE_ORPHAN_DRILL",
    "Drill (BOTH peers, with VOTVCOOP_CAN_DIR set to one folder for both; run it on a fresh host world, one client): "
    "right after the capture of the joiner's world the host destroys one isolated chip pile and the garbage clump and "
    "leaves their class and position for the joiner; when its join sweep has run the joiner looks for a native of "
    "that class within 1 cm of each, and says rig: VERDICT pile-orphan FAIL the moment either survives, PASS when both "
    "are gone, INVALID when the host could not stage both or the joiner held no native there. Reds: "
    "sweep_bound_count_off and sweep_fresh_universe_off.")

CFG_ENUM(chipscrap_drill, "chipscrap_drill", "dev", "off", "off|scoop|joiner|forge_tool|forge_gone|forge_far|kind|kind_exact|kind_all", "VOTVCOOP_CHIPSCRAP_DRILL",
    "Drill (BOTH peers, with VOTVCOOP_CAN_DIR set to one folder for both; run it with --rejoin, one client): a client's "
    "shovel scoop of a trash pile is the host's. scoop: the client walks to a chip pile its director picks, takes a "
    "shovel into its hand, aims and runs the game's own shovel use; the host says rig: VERDICT chipscrap PASS when the "
    "pile is gone and the scrap is born once on both peers, the dig sound reached the asker, and both count the same "
    "piles and props round the pile, FAIL when the host refused the ask, only the client's copy lost the pile or the asker heard no dig, "
    "INVALID when a wait ended on no event. joiner: the client of the second life (--rejoin-env "
    "VOTVCOOP_CHIPSCRAP_DRILL=joiner) counts round the same place once its join has settled and the host says "
    "rig: VERDICT chipscrap-joiner PASS when the counts match its own. forge_tool, forge_gone, forge_far: the client forges a ChipScrapAsk itself (no tool in the hand; the eid of a pile the host destroyed, with the place of a live one; a live pile far beyond reach) and the host says rig: VERDICT chipscrap-tool, chipscrap-gone or chipscrap-far PASS when it refuses with the check's own counted reason, the pile stands and the asker heard use_deny, FAIL when the forged scoop runs. Reds: chip_scrap_host_refuse, chip_scrap_gate_off, chip_scrap_scope_off and, for the forged asks, chip_scrap_judge_off. kind: the host alone spawns an actorChipPile_leaves_C (a subclass that adds no behaviour) and asks the lane's place search for the pile at its spot, then does the same with an actorChipPile_erie_C (its own BeginPlay and restore); `rig: VERDICT chipscrap-kind PASS` when the leaves pile is the answer and the erie pile is not. kind_exact (the lane takes the base class alone) must say FAIL on the first check, kind_all (it takes every subclass) on the second.")

CFG_FLAG(chip_scrap_host_refuse, "chip_scrap_host_refuse", "dev", false, "VOTVCOOP_CHIP_SCRAP_HOST_REFUSE",
    "Drill red (HOST, with chipscrap_drill=scoop on both peers): 1 refuses every ChipScrapAsk, so a client's scoop is "
    "cancelled and never run: the pile stands on both peers with no scrap born and the drill must FAIL at the scoop. "
    "0 = the host judges the ask and runs it, as designed.")

CFG_FLAG(chip_scrap_gate_off, "chip_scrap_gate_off", "dev", false, "VOTVCOOP_CHIP_SCRAP_GATE_OFF",
    "Drill red (CLIENT, with chipscrap_drill=scoop on both peers): 1 lets the client's turnIntoScrap run on its own "
    "copy instead of cancelling it and asking the host, the scoop of before the lane, so the client's pile is gone "
    "and the host's stands and the drill must FAIL on the count mismatch. 0 = the scoop is cancelled and asked of "
    "the host, as designed.")

CFG_FLAG(chip_scrap_scope_off, "chip_scrap_scope_off", "dev", false, "VOTVCOOP_CHIP_SCRAP_SCOPE_OFF",
    "Drill red (HOST, with chipscrap_drill=scoop on both peers): 1 runs a client's scoop outside its requester-feedback "
    "scope, so the dig sound plays on the host's speakers and is routed to no one and the drill must FAIL with \"the "
    "asker heard no dig\". 0 = the body runs inside the asker's scope, as designed.")

CFG_ENUM(chip_scrap_judge_off, "chip_scrap_judge_off", "dev", "off", "off|tool|gone|reach", "VOTVCOOP_CHIP_SCRAP_JUDGE_OFF",
    "Drill red (HOST, with chipscrap_drill=forge_tool|forge_gone|forge_far on both peers): the named check of the scoop "
    "judge is skipped, so the forged ask it refuses runs and the drill must FAIL. tool: the shovel-or-rake hold is not "
    "asked. gone: a named pile that is gone is looked for by place, as an ask with no element is. reach: the sender's "
    "reach of the pile is not measured. off = every check stands, as designed.")
CFG_FLAG(ping_drill, "ping_drill", "dev", false, "VOTVCOOP_PING_DRILL",
    "Drill (BOTH peers): the client pings a point, then the host pings one; both peers must receive both and the "
    "client project both rings. The host says `rig: VERDICT ping`. Red: ping_broadcast_off=1 on the host. Lines "
    "tagged [PING-DRILL].")
CFG_FLAG(ping_broadcast_off, "ping_broadcast_off", "dev", false, "VOTVCOOP_PING_BROADCAST_OFF",
    "Never set in a shipped run: the host shows a ping only to itself (the ping drill's red: it must FAIL).")
CFG_FLAG(ping_key_drill, "ping_key_drill", "dev", false, "VOTVCOOP_PING_KEY_DRILL",
    "Drill (BOTH peers): the ping's key and view ray, pressed as window messages on the client (tap, cooldown, hold, "
    "Alt with another key, the sky, the middle key, the host's refusals), with screenshots of near and far rings and "
    "the off-screen arrow. The host says `rig: VERDICT ping_key`. Red: ping_key_drill_red=1 on the client.")
CFG_FLAG(ping_key_drill_red, "ping_key_drill_red", "dev", false, "VOTVCOOP_PING_KEY_DRILL_RED",
    "The ping key drill's red (client): the key is off, so the first tap sends nothing and the drill must FAIL.")
CFG_FLAG(ping_perf, "ping_perf", "dev", false, "VOTVCOOP_PING_PERF",
    "Perf run (EVERY peer): idle, then each player pings 3 m ahead as often as the cooldown lets, then idle; the "
    "host marks the phases with the drill-chat words active and stop once slot 2 is ready.")
