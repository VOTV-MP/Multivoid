// coop/config/config_registry_rows_dev_photo_album.inc -- the [dev] rows of the photo album's drill, its red arms and knobs.
// Included by config_registry_rows_dev_siblings.inc, so each row keeps its place in every expansion of the list. The entry
// forms are config_registry_rows.inc's.

CFG_FLAG(photo_album_drill, "photo_album_drill", "dev", false, "VOTVCOOP_PHOTO_ALBUM_DRILL",
    "Developer drill of the photo album (every peer; the host and two guests, the second of which rejoins): never set. "
    "The players take, print and delete photographs by the game's own calls, and what each reads of the album is judged "
    "against the host's. The run ends with one line, rig: VERDICT photo-album.")
CFG_FLAG(album_numbers_off, "album_numbers_off", "dev", false, "VOTVCOOP_ALBUM_NUMBERS_OFF",
    "Developer red arm of the photo album drill (every peer): never set. A peer does not fill its album up to its own next "
    "number before its camera appends, so two players who photograph at once give two pictures one number.")
CFG_FLAG(album_print_off, "album_print_off", "dev", false, "VOTVCOOP_ALBUM_PRINT_OFF",
    "Developer red arm of the photo album drill (the GUEST): never set. A peer's word that a picture was printed is not "
    "sent, so the others' prints of it stay blank.")
CFG_FLAG(album_fax_off, "album_fax_off", "dev", false, "VOTVCOOP_ALBUM_FAX_OFF",
    "Developer red arm of the photo album drill (the GUEST): never set. A guest's print is not asked of the host, so it "
    "stands in that guest's world alone.")
CFG_FLAG(album_order_off, "album_order_off", "dev", false, "VOTVCOOP_ALBUM_ORDER_OFF",
    "Developer red arm of the photo album drill (the GUEST): never set. A word about a picture goes at once and not after "
    "the picture, so a word can arrive for a picture nobody holds yet and is dropped.")
CFG_FLAG(album_join_off, "album_join_off", "dev", false, "VOTVCOOP_ALBUM_JOIN_OFF",
    "Developer red arm of the photo album drill (the HOST): never set. A joiner is not sent what changed in the album "
    "since its save was cut.")
CFG_FLAG(album_header_off, "album_header_off", "dev", false, "VOTVCOOP_ALBUM_HEADER_OFF",
    "Developer red arm of the photo album drill (the HOST): never set. A guest's picture is taken whatever bytes stand "
    "before its scan, not only the host's own encoder's.")
CFG_FLAG(album_hold_streams, "album_hold_streams", "dev", false, "VOTVCOOP_ALBUM_HOLD_STREAMS",
    "Developer knob of the photo album drill (a GUEST): lets the drill hold this peer's picture streams and release them "
    "(coop/photo/album_view.h).")
CFG_FLAG(album_forge_header, "album_forge_header", "dev", false, "VOTVCOOP_ALBUM_FORGE_HEADER",
    "Developer knob of the photo album drill (a GUEST): lets the drill send one of this peer's pictures with one value of "
    "a quantisation table changed (coop/photo/album_view.h).")
