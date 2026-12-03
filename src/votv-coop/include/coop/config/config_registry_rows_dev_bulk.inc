// coop/config/config_registry_rows_dev_bulk.inc -- the [dev] rows of the bulk transfer's drill (coop/dev/bulk_drill): the drill,
// the misbehaving sender and the red arms. Included by config_registry_rows_dev_siblings.inc after its other rows, so each
// row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.
CFG_ENUM(bulk_drill, "bulk_drill", "dev", "off", "off|1", "VOTVCOOP_BULK_DRILL",
    "Drill (BOTH peers, the same value): the bulk transfer's rules, each judged where its event happens. 1 registers "
    "the two Dev stream types (6 and 7), adds their budget, logs the stale chunks and turns the sender's dev options on. "
    "Life 1: streams of 1 B to 24 MiB both ways (deflated and raw); a stream past its bound refused; a client's stream "
    "in a direction its type refuses, a second Begin of a type while one is open, a cancel then a new stream, a chunk "
    "after a cancel, and a chunk with a flipped byte; a host's skipped stream id; a high class that goes ahead of a low "
    "one; a connection that closes with a stream open. Life 2 (the rig's --rejoin, --rejoin-marker '[BULK-DRILL] CLIENT "
    "LIFE 1 DONE', --rejoin-env VOTVCOOP_BULK_DRILL_LIFE=2): a stream lands, then a client's skipped stream id ends that "
    "client. Each leg ends on an event (a handle's end, a counter the module keeps, a marker); the first FAIL ends the "
    "drill: 'rig: VERDICT bulk PASS|FAIL|INVALID', PASS at the end of life 2; a wait that never ends says INVALID. Set "
    "bulk_drill_misbehave on both peers. Reds: bulk_bound_off, bulk_crc_skip, bulk_priority_off, bulk_disconnect_keep on "
    "the host; bulk_host_malformed_leave on the client; bulk_malformed_tolerate on the host.")
CFG_FLAG(bulk_drill_misbehave, "bulk_drill_misbehave", "dev", false, "VOTVCOOP_BULK_DRILL_MISBEHAVE",
    "Developer option of the bulk drill (read only while bulk_drill is set; set it on BOTH peers): this peer's sender may "
    "break its own rules when a stream asks it to -- skip an id, send in a direction its type refuses, begin a second stream "
    "of a type, send a chunk after its own cancel. Never in play.")
CFG_FLAG(bulk_bound_off, "bulk_bound_off", "dev", false, "VOTVCOOP_BULK_BOUND_OFF",
    "Developer red arm of the bulk drill: set on the HOST, never in play. The receiver does not refuse a stream past its "
    "type's size bound, so the client's over-bound stream lands and the refused leg must say FAIL.")
CFG_FLAG(bulk_crc_skip, "bulk_crc_skip", "dev", false, "VOTVCOOP_BULK_CRC_SKIP",
    "Developer red arm of the bulk drill: set on the HOST, never in play. The receiver does not compare a stream's CRC, so "
    "the client's stream with a flipped byte lands and the corrupt leg must say FAIL.")
CFG_FLAG(bulk_priority_off, "bulk_priority_off", "dev", false, "VOTVCOOP_BULK_PRIORITY_OFF",
    "Developer red arm of the bulk drill: set on the HOST, never in play. The sender hands its streams over oldest first, "
    "not by class, so a high-class stream waits behind a low one and the priority leg must say FAIL.")
CFG_FLAG(bulk_disconnect_keep, "bulk_disconnect_keep", "dev", false, "VOTVCOOP_BULK_DISCONNECT_KEEP",
    "Developer red arm of the bulk drill: set on the HOST, never in play. The sender keeps a closed connection's streams "
    "and ends none, so its closed line counts no stream and the disconnect leg must say FAIL.")
CFG_FLAG(bulk_host_malformed_leave, "bulk_host_malformed_leave", "dev", false, "VOTVCOOP_BULK_HOST_MALFORMED_LEAVE",
    "Developer red arm of the bulk drill: set on the CLIENT, never in play. The client treats a host's malformed stream as "
    "the host treats a client's: it leaves, so the host-malformed leg must say FAIL at that leave.")
CFG_FLAG(bulk_malformed_tolerate, "bulk_malformed_tolerate", "dev", false, "VOTVCOOP_BULK_MALFORMED_TOLERATE",
    "Developer red arm of the bulk drill: set on the HOST, never in play. The host treats a client's malformed stream as a "
    "client treats the host's: it stays, so the client's next stream lands and the client-malformed leg must say FAIL.")
