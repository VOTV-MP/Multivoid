// coop/config/config_registry_rows_dev_carried.inc -- the [dev] rows of the carried drill (coop/dev/carried_drill): the drill,
// which life of the client this process is, its red arms; those of the backpack measurements (coop/dev/pack_probe), of the
// hand-over's drill (coop/dev/pack_drill) and of the hand-over's own arms (coop/props/pack_handover,
// coop/items/player_profile_stream).
// Included by config_registry_rows_dev_siblings.inc at its end. The entry forms are config_registry_rows.inc's.

CFG_ENUM(carried_drill, "carried_drill", "dev", "off", "off|run|drift|display|hand|old", "VOTVCOOP_CARRIED_DRILL",
    "Drill of the filled containers a guest carries across a rejoin (BOTH peers, a fresh host world, which it mutates): the "
    "host stands a filled backpack and gem box before the client, which wears one and pockets the other, leaves and comes back "
    "(with the rig's --rejoin), and each record must name a slot holding its own fill that no standing container shares. "
    "'rig: VERDICT carried PASS|FAIL|INVALID', said by the client (the host only INVALID, for its own fixture). drift is "
    "run with one step first: the host holds a gem box in its hand until the client has seen it, then empties the hand; the client "
    "runs with hand_skip_init_off, or the arrays do not part (INVALID). display is that step alone, no rejoin: PASS when the "
    "client's GObjStack is as long after it as before, FAIL when the display took a slot. hand (no rejoin): the client takes the "
    "filled gem box into its hand and one record out of it; PASS when the next profile poll sends and the host's stored profile "
    "then holds one less. old: after the client leaves, the host seeds its store with a profile of the old form whose two bags "
    "name a slot nobody claims and a standing chest's; the rejoined client's first bag must hold its records, the second none, "
    "the chest untouched.")
CFG_ENUM(carried_drill_life, "carried_drill_life", "dev", "1", "1|2", "VOTVCOOP_CARRIED_DRILL_LIFE",
    "Which life of carried_drill's client this process is: the rig sets 2 when it restarts the client after the line "
    "'[CARRIED-DRILL] CLIENT LIFE DONE'.")
CFG_FLAG(carried_contents_off, "carried_contents_off", "dev", false, "VOTVCOOP_CARRIED_CONTENTS_OFF",
    "Developer red arm (the CLIENT) of carried_drill=drift: the profile keeps each container's index and leaves its contents "
    "out, so the rejoined client's records name slots of another machine (FAIL).")
CFG_FLAG(carried_hand_off, "carried_hand_off", "dev", false, "VOTVCOOP_CARRIED_HAND_OFF",
    "Developer red arm (the CLIENT) of carried_drill=hand: the poll hashes the held records as they stand, so a take out of the "
    "bag in the hand sends nothing (FAIL).")
CFG_FLAG(carried_claim_off, "carried_claim_off", "dev", false, "VOTVCOOP_CARRIED_CLAIM_OFF",
    "Developer red arm (the HOST) of carried_drill=old: the conversion takes every slot an old bag names as free, so the bag "
    "that names the standing chest's comes back full (FAIL).")
CFG_FLAG(pack_probe, "pack_probe", "dev", false, "VOTVCOOP_PACK_PROBE",
    "Developer probe (BOTH peers, a fresh host world, which it mutates) of what putting on a backpack does: the host stands "
    "filled backpacks before the client, whose game captures one with its contents and gives it back through AddEquipment, "
    "uses two by the pack's own options with equip() watched, has one use cancelled and the pack ended by the host, and "
    "writes the captured record into a full inventory. Each measurement is one 'pack_probe: M<n>' line; "
    "'rig: VERDICT pack-probe PASS' when all four have an answer, whatever it is, INVALID at the step that could not be "
    "measured.")
CFG_ENUM(pack_drill, "pack_drill", "dev", "off", "off|wear|held|kept|race|full|refused|putdown", "VOTVCOOP_PACK_DRILL",
    "Drill of the backpack hand-over (every peer, a fresh host world, which it mutates): the host stands a filled backpack "
    "before the guest, which walks to it and uses its equip option; the host judges, 'rig: VERDICT pack PASS|FAIL|INVALID "
    "-- <arm>: ...'. wear: one pack, worn with its whole fill, filed and covered, also after a rejoin. held (the guest with "
    "pack_hold_profile): the profile from before the ask does not take the pack out of the stored one. kept (the guest with "
    "pack_file_fail): the pack stays in the stored profile and comes back after a rejoin. race (two guests): one gets it. "
    "full: no free equipment slot, no ask. refused: the host holds the pack in its own grab and the use is refused with its "
    "line; let go, the next use is granted. putdown: the worn pack is taken off, dropped and then with full pockets, and one "
    "pack stands on both peers.")
CFG_ENUM(pack_drill_life, "pack_drill_life", "dev", "1", "1|2", "VOTVCOOP_PACK_DRILL_LIFE",
    "Which life of pack_drill's guest this process is: the rig sets 2 when it restarts the client after the line "
    "'[PACK-DRILL] CLIENT LIFE DONE'.")
CFG_FLAG(pack_gate_off, "pack_gate_off", "dev", false, "VOTVCOOP_PACK_GATE_OFF",
    "Developer red arm (the CLIENT) of the backpack hand-over: a backpack's equip() runs on the client as the game wrote "
    "it, and the host is not asked.")
CFG_FLAG(pack_holder_off, "pack_holder_off", "dev", false, "VOTVCOOP_PACK_HOLDER_OFF",
    "Developer red arm (the HOST) of the backpack hand-over: a pack in somebody's hands is handed over like one that lies "
    "free.")
CFG_FLAG(pack_hold_profile, "pack_hold_profile", "dev", false, "VOTVCOOP_PACK_HOLD_PROFILE",
    "Developer arm (the CLIENT) of the backpack hand-over: from the first ask on, the client sends the host no new profile; "
    "the last one sent before the ask goes once more, with its old serial, when the grant's reply is in.")
CFG_FLAG(pack_stale_ok, "pack_stale_ok", "dev", false, "VOTVCOOP_PACK_STALE_OK",
    "Developer red arm (the HOST) of the backpack hand-over: a guest's profile older than the hand-over is stored all "
    "the same.")
CFG_INT(pack_news_fail, "pack_news_fail", "dev", 0, 0, 1000, "VOTVCOOP_PACK_NEWS_FAIL",
    "Developer arm (the HOST) of the backpack hand-over: the first N sends of the news to the guest answer as ones that "
    "could not be queued.")
CFG_FLAG(pack_file_fail, "pack_file_fail", "dev", false, "VOTVCOOP_PACK_FILE_FAIL",
    "Developer arm (the CLIENT) of the backpack hand-over: placing the pack's contents into this world's save object "
    "refuses, so the pack is kept and added to the profiles sent.")
CFG_FLAG(pack_file_fail_drop, "pack_file_fail_drop", "dev", false, "VOTVCOOP_PACK_FILE_FAIL_DROP",
    "Developer red arm (the CLIENT) of the backpack hand-over: a kept pack is not added to the profiles sent.")
