// coop/config/config_registry_rows_dev_bulk_record.inc -- the [dev] rows of the bulk record drill (coop/dev/bulk_record_drill): the
// drill and its two red arms. Included by config_registry_rows_dev_siblings.inc after the bulk transfer's own rows, so each row keeps
// its place in every expansion of the list. The entry forms are config_registry_rows.inc's.
CFG_ENUM(bulk_record_drill, "bulk_record_drill", "dev", "off", "off|bigrecord|bigorder|bigjoin|bigdrop|bigput", "VOTVCOOP_BULK_RECORD_DRILL",
    "Drill (BOTH peers, the same value; run on a world whose join passes a prop's record the blob ceiling): a record or a container's "
    "contents past the blob ceiling crosses as a bulk stream and lands as the sender's newest state. bigrecord -- the join on the rig's "
    "save: a record past the ceiling that the host streams at the join must land on the client with the host's hash, said at the client's "
    "apply. bigorder -- the host fills a basket with photo-bearing drives through the inventory's own add (past the ceiling), and when "
    "its stream begins takes all but one out through the game's extract and publishes the small contents: the client must end with the "
    "small contents, the stream landing first. bigjoin (a second client; the host fills while slot 2 is connected and not world-ready): "
    "both clients' copies equal the host's at their stream's apply. bigdrop -- a client fills a drive box with two photo drives and "
    "publishes its record (a client-to-host stream): the host's copy must hold both photos. bigput -- the host fills a basket past "
    "the blob ceiling and a client puts one more drive into it through the game's own put: the host's judgment of that put is "
    "PASS when granted and FAIL when refused for the byte cap. Each says 'rig: VERDICT "
    "bulkrecord-<arm> PASS|FAIL|INVALID' at its event; a time bound says INVALID only.")
CFG_FLAG(bulk_record_off, "bulk_record_off", "dev", false, "VOTVCOOP_BULK_RECORD_OFF",
    "Developer red arm of the bulk record drill (the host): never set. A record or contents past the blob ceiling is refused, as it "
    "was before the bulk path, so the drill's arm must FAIL at the host's refusal.")
CFG_FLAG(record_feeder_off, "record_feeder_off", "dev", false, "VOTVCOOP_RECORD_FEEDER_OFF",
    "Developer red arm of the bulk record drill (bigorder, the host): never set. The feeder keeps no stickiness, so a small publish "
    "of a key whose stream is outstanding goes at once on the Default lane and the older stream lands after it: the client ends with "
    "the stale contents and the arm must FAIL.")
CFG_FLAG(put_chunk_ceiling, "put_chunk_ceiling", "dev", false, "VOTVCOOP_PUT_CHUNK_CEILING",
    "Developer red arm of the bulk record drill (bigput, the host): never set. The host judges a client's put into a container "
    "against the raw blob chunk ceiling, as it did before a slice past it crossed as a bulk stream, so the put the stream "
    "carries is refused as NoSpace (byte cap) and the arm must FAIL.")
