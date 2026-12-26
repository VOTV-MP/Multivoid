// coop/config/config_registry_rows_dev_photo.inc -- the [dev] rows of the photo drills (the shared album, a paid delivery) and their
// reds, included by config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's.

CFG_ENUM(photo_drill, "photo_drill", "dev", "off", "off|on|red", "VOTVCOOP_PHOTO_DRILL",
    "Drill (BOTH peers, coop/dev/photo_drill.h): both add a photograph to the album at about one moment, and with the Photography "
    "Plus mod both add to one of its lists, the client writes a value it may not and buys a page, and last deletes the host's "
    "photograph. Both peers say a failure; the host says `rig: VERDICT photo PASS` when its world holds all of it. red: no peer "
    "keeps to numbers of its own, so both photographs take one number and the drill must FAIL.")
CFG_ENUM(photo_delivery_drill, "photo_delivery_drill", "dev", "off", "off|on|red", "VOTVCOOP_PHOTO_DELIVERY_DRILL",
    "Drill (BOTH peers with Photography Plus, coop/dev/photo_delivery_drill.h): the host's drone flies out with a counted photograph "
    "while an order waits. The host says `rig: VERDICT photo_delivery PASS` when the photo task is paid at that sale and the drone has "
    "left with the order. red: the drone is not held for the mod and the drill must FAIL.")
CFG_ENUM(photo_trip_drill, "photo_trip_drill", "dev", "off", "off|on|red", "VOTVCOOP_PHOTO_TRIP_DRILL",
    "Drill (BOTH peers with Photography Plus, coop/dev/photo_trip_drill.h): both pause the game as it does before a travel to another "
    "level, and the client brings a photograph back from one and takes one in a dream [dev writes]. The host says `rig: VERDICT "
    "photo_trip PASS` when the mod noted both trips and its own album and progress hold both photographs. red: the mod is not told of "
    "the pause and the drill must FAIL.")
CFG_ENUM(photo_story_drill, "photo_story_drill", "dev", "off", "off|on|red", "VOTVCOOP_PHOTO_STORY_DRILL",
    "Drill (BOTH peers with Photography Plus, coop/dev/photo_story_drill.h): the host sets another place for the photo task and "
    "stages a still delivery and a broken fax [dev writes]; the client must hold the place, keep its story switches down, and set "
    "the delivery loose and mend the fax for everybody. The host says `rig: VERDICT photo_story PASS` when its world holds both. "
    "red: coop/photo/photo_story does nothing and the client must say FAIL.")
