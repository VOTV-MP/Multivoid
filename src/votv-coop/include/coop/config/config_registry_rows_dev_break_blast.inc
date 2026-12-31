// coop/config/config_registry_rows_dev_break_blast.inc -- the [dev] row of the drill of the props whose break is a blast
// (coop/dev/break_blast_drill). Included by config_registry_rows_dev_siblings.inc. The entry forms are
// config_registry_rows.inc's.

CFG_FLAG(break_blast_drill, "break_blast_drill", "dev", false, "VOTVCOOP_BREAK_BLAST_DRILL",
    "Drill (the host and its first guest), a guest breaks props that blast. For each of a bomb barrel, a gas can hit, a "
    "gas can burned, a bomb bottle, an exploding crystal, an explosive drive and a burning helium balloon, the host lays "
    "one beside the guest, the guest grabs it and gives it a lethal hit or fire, and the host must make exactly one blast "
    "that the guest sees once, with the prop gone on both. One more gas can the guest pushes, takes 15 m up while the "
    "push's row stands on it, and hits there: the host must break it too. A break the host refuses is a FAIL. A guard "
    "keeps both players alive. Ends on rig: VERDICT break_blast PASS|FAIL|INVALID. Its red is break_request_off on the "
    "guest, which must FAIL with no blast.")
