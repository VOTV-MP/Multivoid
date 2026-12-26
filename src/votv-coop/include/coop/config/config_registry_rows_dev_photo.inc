// coop/config/config_registry_rows_dev_photo.inc -- the [dev] row of the shared photo album's drill and its red, included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(photo_drill, "photo_drill", "dev", "off", "off|on|red", "VOTVCOOP_PHOTO_DRILL",
    "Drill (BOTH peers, coop/dev/photo_drill.h): both add a photograph to the album at about one moment, and with the Photography "
    "Plus mod both add to one of its lists, the client writes a value it may not and buys a page, and last deletes the host's "
    "photograph. Both peers say a failure; the host says `rig: VERDICT photo PASS` when its world holds all of it. red: no peer "
    "keeps to numbers of its own, so both photographs take one number and the drill must FAIL.")
