// coop/config/config_registry_rows_dev_picture.inc -- the [dev] rows of the custom picture drill (coop/object_content/kinds/custom_picture_names):
// its arms and its reds. Included by config_registry_rows_dev_siblings.inc after the switch rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(picture_drill, "picture_drill", "dev", "off", "off|frame|poster|rug|flag|ownpick|join|forged|record", "VOTVCOOP_PICTURE_DRILL",
    "Drill (BOTH peers, the same value; one client): a custom picture is the host's, by its file name and by its bytes. frame, "
    "poster, rug and flag (the client's content.custom is all): the host writes drill pictures into its own Assets folder "
    "(mvdrill_<pid>_<n>.png), has the game import them, paints a piece with picture 0 and another piece of the kind with picture 1 "
    "(it names both to the client), and removes the files at the end. The client's director walks to its copy of the first piece, "
    "and once both pictures are held it picks picture 1's mv_ entry as the picker does (the piece's intComs_texturePickerApply). "
    "The pick is cancelled on the copy and asked of the host: the host says FAIL (the pick never reached the host) when no ask "
    "came before the client's word, and FAIL when it refused the ask; else it sends its piece's name, and the client says PASS "
    "when its copy shows picture 1's name and texture and the host's piece holds it, FAIL when it does not. ownpick: the host "
    "names a frame; the client picks a picture of its own folder, which is refused here: PASS when the hint is said and nothing "
    "is asked. join: the host spawns a frame, a held poster, a held rug and a flag and picks a name on each before the client "
    "joins; the joiner says PASS when every copy shows the host's name once bound (the names ride the props' records), FAIL when "
    "one does not. forged: the host spawns a frame 25 m away and names it; the client sends a PictureAsk for it with another "
    "name, by hand past its gate; the host says FAIL (a forged out-of-reach pick landed) when its frame took the name, and the "
    "client PASS when its copy still shows the host's name after the host's refusal. record: the host names a frame; the client "
    "writes another name on its copy and sends the copy's record as its own; the host says FAIL when its frame took the name, "
    "and the client PASS when its copy shows the host's name again. Each verdict is 'rig: VERDICT picture-<arm> "
    "PASS|FAIL|INVALID'; a bound passing says INVALID. Reds: picture_ask_off on the client (frame..flag), picture_publish_off "
    "(frame..flag), picture_reach_off (forged) and picture_claim_off (record) on the host.")
CFG_FLAG(picture_ask_off, "picture_ask_off", "dev", false, "VOTVCOOP_PICTURE_ASK_OFF",
    "Developer red arm of the picture drill's pick arms (the CLIENT): never set. A client's pick runs on its own copy and asks "
    "nothing of the host, so the host's piece keeps its name and the drill must say FAIL (the pick never reached the host).")
CFG_FLAG(picture_publish_off, "picture_publish_off", "dev", false, "VOTVCOOP_PICTURE_PUBLISH_OFF",
    "Developer red arm of the picture drill's pick arms (the HOST): never set. A pick that landed on the host's piece is sent to "
    "no client, so the asker's copy keeps its old name and the drill must say FAIL.")
CFG_FLAG(picture_claim_off, "picture_claim_off", "dev", false, "VOTVCOOP_PICTURE_CLAIM_OFF",
    "Developer red arm of the picture drill's record arm (the HOST): never set. The lane does not claim the pieces' record field, "
    "so a client's record writes the host's frame's name and the drill must say FAIL.")
CFG_FLAG(picture_reach_off, "picture_reach_off", "dev", false, "VOTVCOOP_PICTURE_REACH_OFF",
    "Developer red arm of the picture drill's forged arm (the HOST): never set. The host does not measure the sender's reach of "
    "the piece, so a forged pick of a frame 25 m away lands and the drill must say FAIL.")
