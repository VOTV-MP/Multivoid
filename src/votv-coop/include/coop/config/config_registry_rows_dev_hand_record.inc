// coop/config/config_registry_rows_dev_hand_record.inc -- the [dev] rows of the held item's record drill and its red arms
// (coop/dev/hand_record_drill): the drill's mode, and the three knobs that take a piece of the lane away. Included by
// config_registry_rows_dev.inc after the prop-properties rows, so each row keeps its place in every expansion of the
// list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(hand_record_drill, "hand_record_drill", "dev", "off", "off|can|hand|joiner|forge|hostile|keyless|oversize|bounds|nonfinite|longtext|box|display|park",
    "VOTVCOOP_HAND_RECORD_DRILL",
    "Drill (BOTH peers; the host says the verdict `rig: VERDICT hand-record`): a held item's own record reaches the "
    "other players' mirrors of that hand. can -- the client opens a can and eats from it, drops it and eats from the "
    "dropped can: the host's copy carries each state at the client's mark; then it picks the can up and drops it again, and both "
    "copies must carry the state it was dropped with (INVALID when no new actor was born under the known key). hand -- the client holds a can and opens it "
    "and eats from it twice, then empties its hand: the host's mirror of that hand shows each state and the host clears "
    "its record. joiner -- the host holds an opened can before the client joins: the client's mirror of the host's hand "
    "shows it at the join's snapshot, and the client's copy of the record is cleared when the host empties its hand. "
    "forge -- the client sends a record whose class its hand does not hold: the host refuses it. hostile -- the client "
    "sends a record of its held can that names a class resolving to no class: the host refuses it and stores none (FAIL if it is stored). "
    "keyless, oversize, bounds, nonfinite -- the same arm for a record without its key, over the lane's 32 KB ceiling, with a string "
    "past the 8192-char bound, with a NaN. longtext -- the same send of a record carrying a 3000-char string, a paper's page: "
    "the host must store it, the page in the stored record (FAIL if it refuses it). box -- the client holds an order box, whose record names its items' classes: the host must store it. "
    "display -- the host holds a floppy disc, whose loadData turns physics on; the client's mirror of it, read one drill "
    "tick after the record is written into it, must neither simulate physics nor collide (the red hand_display_redo_off on the client). "
    "park -- the client sends a record of its held can that names a registry prop class the host has not loaded: the host parks it "
    "(its log line says so), the drill loads that class on the host, and the host must finish the record on the first serve after "
    "the object index's announce (PASS when the stored record names the class; FAIL when the host refused the record, stored it "
    "before the class loaded, or a serve after the announce left it parked; INVALID when it never parked or the class did not load). "
    "The red is hand_record_park_red on the host.")
CFG_FLAG(hand_record_park_red, "hand_record_park_red", "dev", false, "VOTVCOOP_HAND_RECORD_PARK_RED",
    "Developer red arm (the host) of the park drill: the host counts the object index's class-loaded announce and wakes no parked "
    "record, so the record stays parked after the class loaded and a serve after the announce leaves it there (FAIL).")
CFG_FLAG(hand_record_relay_off, "hand_record_relay_off", "dev", false, "VOTVCOOP_HAND_RECORD_RELAY_OFF",
    "Developer red arm (the host) of the joiner drill: the host stores each hand's record and sends no peer anything, "
    "the join snapshot included, so the joiner's mirror of the host's hand stays at the class defaults (FAIL at the "
    "client's mark).")
CFG_FLAG(hand_record_clear_off, "hand_record_clear_off", "dev", false, "VOTVCOOP_HAND_RECORD_CLEAR_OFF",
    "Developer red arm (the host) of the joiner drill: the host clears a hand's record but sends no empty record, so "
    "the client keeps the old item's record after the host's hand empties (FAIL at the client's second mark).")
CFG_FLAG(can_adopt_off, "can_adopt_off", "dev", false, "VOTVCOOP_CAN_ADOPT_OFF",
    "Developer red arm of the can drill: a new actor under a known can Key is compared with what this peer knew, as "
    "before the adoption, so the host's rebirth, born with defaults (measured), publishes them as its change. Read by the can arm's second birth "
    "(FAIL when the host publishes for that Key between the pickup and the rest); the relay and clear reds are read by the joiner arm.")
CFG_FLAG(hand_display_redo_off, "hand_display_redo_off", "dev", false, "VOTVCOOP_HAND_DISPLAY_REDO_OFF",
    "Developer red arm (the peer that holds the mirror) of the display arm: a record written into a hand mirror is not "
    "followed by the display setup, so the item's own loadData leaves its physics on (FAIL at the display read).")
CFG_FLAG(hand_skip_init_off, "hand_skip_init_off", "dev", false, "VOTVCOOP_HAND_SKIP_INIT_OFF",
    "Developer red arm (the peer that holds the mirror) of carried_drill=display: the copy of a container another player holds "
    "runs its inventory's init, which appends a slot to this peer's GObjStack alone (FAIL at the length read). carried_drill=drift "
    "needs it on the client: it is how the drill parts the two arrays.")
CFG_FLAG(hand_record_long_text_off, "hand_record_long_text_off", "dev", false, "VOTVCOOP_HAND_RECORD_LONG_TEXT_OFF",
    "Developer red arm (the host) of the longtext arm: a held record's string is bounded at a name's 96 chars, as before "
    "free text had its own 8192-char bound, so the host refuses a paper's page (FAIL at the host's count).")
