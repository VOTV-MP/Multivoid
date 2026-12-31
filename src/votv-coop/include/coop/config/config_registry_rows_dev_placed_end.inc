// coop/config/config_registry_rows_dev_placed_end.inc -- the [dev] rows of the drill of a prop placed again within one
// round trip (coop/dev/placed_end_drill): the drill and its red arm. Included by config_registry_rows_dev_siblings.inc,
// so each row keeps its place in every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_FLAG(placed_end_drill, "placed_end_drill", "dev", false, "VOTVCOOP_PLACED_END_DRILL",
    "Drill (BOTH peers; one client; a fresh host world, which it changes): a prop placed, taken back and placed again within "
    "one round trip keeps its contents. The client takes a backpack with two drives, places it, takes it back as its drop "
    "goes out, places it again and puts two drives in. rig: VERDICT placed_end PASS when the host holds one prop under the "
    "key, the client's, with both drives; FAIL when it does not; INVALID when the host's spawn of the first placing never "
    "met the client's wait, or a step ended on no event. Red: placed_end_red=key (client).")
CFG_ENUM(placed_end_red, "placed_end_red", "dev", "off", "off|key", "VOTVCOOP_PLACED_END_RED",
    "Developer red arm of the placed_end drill (the CLIENT): never set. key = a prop's spawn that comes while the client's "
    "end of its key is unanswered is not kept and binds by key: the drill must say FAIL. off = as designed.")
