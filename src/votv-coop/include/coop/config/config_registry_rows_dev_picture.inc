// coop/config/config_registry_rows_dev_picture.inc -- the [dev] rows of the custom picture drill (coop/custom_picture/custom_picture_names):
// its arms and its reds. Included by config_registry_rows_dev_siblings.inc after the switch rows, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(picture_drill, "picture_drill", "dev", "off", "off|frame|poster|rug|flag|ownpick|cross|join|deny|policyoff|forged|record|hostrefresh|clientrefresh|hostile|record_client|birth|rejoin|cached|damaged|several|later|click|remember|nothing|kept|no",
    "VOTVCOOP_PICTURE_DRILL",
    "Drill (BOTH peers, the same value; one client): a custom picture is the host's, by its file name and by its bytes. The host "
    "writes drill pictures into the rig's asset folder (rig_asset_folder, the same path on both peers: an arm says INVALID when it is "
    "not set; mvdrill_<pid>_<n>.png, any a killed run left are swept first), has the game import them, paints its pieces with "
    "them, and removes them and the folders it made at the end. frame, poster, rug and flag (the client's content.custom is all): the host paints a "
    "piece with picture 0 and another piece of the kind with picture 1; the client's director walks to its copy, and once both "
    "are held it picks picture 1's mv_ entry as the picker does (the piece's intComs_texturePickerApply). The pick is cancelled on "
    "the copy and asked of the host: the host says FAIL when no ask came before the client's word or it refused the ask; else "
    "the client says PASS when its copy shows picture 1's name and texture and the host's piece holds it. ownpick: the client "
    "picks a picture of its own folder, which is refused here: PASS when the hint is said and nothing is asked. cross (all): the "
    "host paints a frame of each size, a held poster, a held rug, a flag, and a wall poster (poster_c_C) and a wall rug "
    "(rug_c_C) as the game's own placement spawns them; the client says PASS when each copy's texture is the texture its store "
    "holds for the row's id and that id is the one the host announced, FAIL at the paint (a script-gate POST watch on the paint "
    "rows) of a copy the host's name reached through the family's write, whose picture landed and that is painted under another name or texture. join (all, the client launched once the host says every piece is painted): "
    "the host paints a frame, a held poster and a held rug; PASS when each joiner copy shows its held texture (INVALID when no copy took its name before its row). deny "
    "(ask, the prompt left unanswered): the host paints a piece with picture 0, the client's row for it is parked, the host "
    "repaints with picture 1 and refreshes its files so picture 0 is no longer kept, then the client answers all: PASS when its "
    "asks fall to 0 (picture 0's by the host's denial) and the piece shows picture 1; FAIL when an ask is still out once "
    "picture 1 landed (red picture_drill_no_deny). policyoff (off): the host paints a piece; INVALID when the client's own "
    "list holds no texture of the painted name (the hide is not tested); PASS when the client sent no Want and its copy shows the "
    "class default texture the gate writes for a hidden piece, not its own texture of that name. forged (all): the host paints two frames 25 m away with picture 0 and 1; the client sends a family request "
    "for the first with picture 1's real id prefix, by hand past its gate; the host says FAIL when its frame took the name or the refusal was not for its reach, and the client PASS when "
    "its copy still shows the host's name after the refusal. record: the host names a frame; the client writes another name on "
    "its copy and sends the copy's record as its own; the host says PASS when its frame still holds its own name after the record landed on its field keep, FAIL when its frame took the name; "
    "the client's own copy stays as it wrote it (a client keeps its own value of the field) and says nothing. hostrefresh (all): the host paints a frame with picture 0 and the client shows it (held); "
    "the host then writes picture 0's file again with another pattern under the same name and calls importAssets, re-encodes it and "
    "announces a new id for the same (list, name); PASS at the POST of the copy's paint that shows the texture the client's store holds "
    "for the new id, FAIL at one that shows another after the new id landed. clientrefresh (all): the client shows the host's "
    "picture 0, the host repaints the piece with picture 1 and the client shows its held texture; the client then calls its own "
    "importAssets and says FAIL when that POST does not list picture 0, which no piece shows, under its mv_ name again, else PASS. hostile (all, both "
    "peers with the same picture_forge): the host forges the one thing picture_forge names and the client says PASS at the refusal "
    "the forged thing meets, FAIL at the event where it is applied (a texture made from it, a table or a store past its bound). Every arm needs the world's custom content rule on (a flag's and a frame's own "
    "paint refuse without it): both peers say INVALID at the start when it is off (start the host with "
    "new_game_rules=customContent=1). Each verdict is 'rig: VERDICT picture-<arm> PASS|FAIL|INVALID'; a bound "
    "passing says INVALID. frame, poster, rug, flag, cross, join, birth, hostrefresh, clientrefresh, rejoin, cached, damaged and "
    "deny also judge the pixels of each landed picture (the fixtures have a see-through border and bands of alpha): the client "
    "reads the file its store kept and compares it with the fixture made again from the name, alpha exact at 0 and 255 and within "
    "3 between, colour within 2 at every alpha; FAIL names the first wrong texel, INVALID when the file is never kept, and "
    "the PASS waits for it. A store that keeps nothing judges none. record_client (all): once the family has written the host's name on the client's copy, the host sends that "
    "copy a record with a blank name; PASS at the record's landing when the copy still names the host's picture, FAIL when it does not. "
    "birth (all): the host's player holds a named flag (Hold Object) and drops it (simulateDrop), which births a new flag from its record; "
    "the client says FAIL at the host's word when its copy of the new flag does not name the host's picture, PASS when it shows the "
    "texture its store holds. rejoin, cached and damaged (run with --rejoin --rejoin-marker \"rig: MARK picture-kept\" "
    "--rejoin-env VOTVCOOP_PICTURE_DRILL_LIFE=2): the host paints three frames; the client's first life (content.custom all) "
    "shows them, waits until its store keeps the three files and nothing is left to write, and says that line; damaged first "
    "turns one byte of picture 0's kept file. The second life is judged when every row is in and nothing is left to do: rejoin "
    "asks nothing and holds all three; cached (life 2 under content.custom=cached) asks nothing, holds three, and the host's "
    "fourth piece, painted while the client was gone, is not held and shows the class default; damaged counts one kept file "
    "that did not hash, asks once and holds three; then PASS when each copy shows its picture. Reds: prop_act_hostrun_pre_off on the client (frame..flag), prop_act_state_off (frame..flag) and "
    "prop_act_reach_off (forged), picture_claim_off (record) and picture_drill_no_deny (deny) on the host, prop_act_born_off with "
    "prop_act_state_off (birth, the host); picture_red_gate_off (join), fieldmask_client_keep_off (record_client), "
    "content_red_store_blind (rejoin, cached) and content_red_store_hash_off (damaged), both given to the second life only, "
    "picture_red_reappend_off (clientrefresh), picture_red_idcheck_off (hostile, wrongid) and picture_red_wantcheck_off (hostile, begin) "
    "on the client. The consent arms (the client's content.custom ask, an empty memory for this host): the host paints three "
    "frames before the client joins (nothing: none) and hangs a fourth when the client asks for it. several: the host holds two "
    "encodes until the client's first row is in; PASS when the window's first list says three and a yes asks for and holds "
    "three (red content_no_wait on the client: it lists one). later: as several, then the fourth waits behind one line and "
    "the Players page's count until the window opened again takes it (red content_allow_all on the client: it is asked for by "
    "itself). click: the fourth is named between the window's list and the click and is not asked for. remember (the client with "
    "drill_cursor=1; run with --rejoin --rejoin-marker \"rig: MARK picture-kept\" --rejoin-env VOTVCOOP_PICTURE_DRILL_LIFE=2): a "
    "yes with Remember brings the fourth with no row, and the window opened again has the box ticked; Download there is clicked and "
    "keeps the yes; the window opened once more has its box unticked and Download clicked, which takes the kept yes back; the "
    "next join's window then comes again with nothing asked before an answer, and a Forget narrows the new yes to the listed. nothing: no window, one row. "
    "kept (run with --rejoin --rejoin-marker \"rig: MARK picture-kept\" --rejoin-env VOTVCOOP_PICTURE_DRILL_LIFE=2): the "
    "second life's window says all three are here, its button reads Show and nothing is asked. no: Not now, then the fourth: "
    "nothing asked, held or said. Every one but kept runs the client with content.keep=off, so no earlier run's files count.")
CFG_INT(picture_drill_life, "picture_drill_life", "dev", 1, 1, 2, "VOTVCOOP_PICTURE_DRILL_LIFE",
    "Which life of a picture_drill arm that comes back (rejoin, cached, damaged, kept, remember) this CLIENT is in: 1 the first join, 2 the one after "
    "it was killed and came back. The rig sets it with --rejoin-env.")
CFG_FLAG(picture_claim_off, "picture_claim_off", "dev", false, "VOTVCOOP_PICTURE_CLAIM_OFF",
    "Developer red arm of the picture drill's record arm (the HOST): never set. The lane does not claim the pieces' record field, "
    "so a client's record writes the host's frame's name and the drill must say FAIL.")
CFG_FLAG(mv_name_record_off, "mv_name_record_off", "dev", false, "VOTVCOOP_MV_NAME_RECORD_OFF",
    "Developer red arm of a guest's picture on an item (the HOST): never set. The host refuses a client's record that names a picture "
    "of the host's by the client's `mv_` name, as it refuses a name it never announced, so the host's copy keeps the class default.")
CFG_FLAG(picture_drill_no_deny, "picture_drill_no_deny", "dev", false, "VOTVCOOP_PICTURE_DRILL_NO_DENY",
    "Developer red arm of the picture drill's deny arm (the HOST): never set. The host decides to deny a Want for a picture it no "
    "longer keeps and sends no denial, so the client's ask stays outstanding and the drill must say FAIL.")
CFG_FLAG(picture_drill_line, "picture_drill_line", "dev", false, "VOTVCOOP_PICTURE_DRILL_LINE",
    "Drill of the picture download's line (the CLIENT of a picture_drill arm that downloads, such as frame, with ui.language=en and ui.netstats off): "
    "while pictures are in flight the block above the network lines must be up and hold 'downloading pictures', and it must be "
    "gone once the last arrived. 'rig: VERDICT picture-line PASS|FAIL|INVALID'; lines tagged [PICTURE-LINE].")
CFG_FLAG(picture_drill_line_off, "picture_drill_line_off", "dev", false, "VOTVCOOP_PICTURE_DRILL_LINE_OFF",
    "Developer red arm of picture_drill_line (the CLIENT): never set. The network lines leave the download out, and the drill must "
    "say FAIL.")
CFG_ENUM(picture_forge, "picture_forge", "dev", "off", "off|begin|wrongid|ihdr|bomb|filter|rows|ids", "VOTVCOOP_PICTURE_FORGE",
    "Developer knob for the picture drill's hostile arm (the HOST; never set otherwise): the host forges exactly one thing of what it "
    "announces or answers, from the bytes of its own encoded fixture. begin: the picture is streamed to the client with no row, so it "
    "never asked. wrongid: another valid picture's bytes answer the row's id. ihdr: the row names a PNG whose IHDR says 2048 x 2048. "
    "bomb: the row names a PNG whose IDAT inflates past what its IHDR announces. filter: the row names a PNG with a filter byte of 5 "
    "on one row. rows: 300 more rows nothing names. ids: 40 rows, each with a picture, for 40 pieces placed under those names.")
CFG_FLAG(picture_red_gate_off, "picture_red_gate_off", "dev", false, "VOTVCOOP_PICTURE_RED_GATE_OFF",
    "Developer red arm of the picture drill's join arm (the CLIENT): never set. The paint gate neither swaps nor cancels a paint, so "
    "a joiner's copy shows its own file of the host's name, and the drill must say FAIL.")
CFG_FLAG(picture_red_reappend_off, "picture_red_reappend_off", "dev", false, "VOTVCOOP_PICTURE_RED_REAPPEND_OFF",
    "Developer red arm of the picture drill's clientrefresh arm (the CLIENT): never set. The importAssets POST does not list the held "
    "pictures under their mv_ names again, and the drill must say FAIL.")
CFG_FLAG(picture_red_idcheck_off, "picture_red_idcheck_off", "dev", false, "VOTVCOOP_PICTURE_RED_IDCHECK_OFF",
    "Developer red arm of the picture drill's hostile arm with picture_forge=wrongid (the CLIENT): never set. The bytes of a picture "
    "are not hashed against the id asked for, so another picture's bytes apply, and the drill must say FAIL.")
CFG_FLAG(picture_red_wantcheck_off, "picture_red_wantcheck_off", "dev", false, "VOTVCOOP_PICTURE_RED_WANTCHECK_OFF",
    "Developer red arm of the picture drill's hostile arm with picture_forge=begin (the CLIENT): never set. A stream no ask names is "
    "admitted, and the drill must say FAIL.")
CFG_FLAG(content_allow_all, "content_allow_all", "dev", false, "VOTVCOOP_CONTENT_ALLOW_ALL",
    "Developer red arm of the picture drill's later arm (the CLIENT): never set. A file of a kind answered for the files a window "
    "listed may be downloaded whether the window listed it or not, and the drill must say FAIL.")
CFG_FLAG(content_no_wait, "content_no_wait", "dev", false, "VOTVCOOP_CONTENT_NO_WAIT",
    "Developer red arm of the picture drill's several arm (the CLIENT): never set. The first file the host names counts as the "
    "end of its list, so the window opens on one of three, and the drill must say FAIL.")
CFG_FLAG(content_late_row, "content_late_row", "dev", false, "VOTVCOOP_CONTENT_LATE_ROW",
    "Developer red arm of the printer model drill's late arm (the CLIENT): never set. Only the first group of files the host "
    "names after the join is told, so a later one is not and the drill must say FAIL.")
CFG_FLAG(content_silent_picture, "content_silent_picture", "dev", false, "VOTVCOOP_CONTENT_SILENT_PICTURE",
    "Developer red arm of the printer model drill's late arm, its picture leg (the CLIENT): never set. A picture named in play "
    "gets no line, and the drill must say FAIL.")
CFG_FLAG(content_red_store_blind, "content_red_store_blind", "dev", false, "VOTVCOOP_CONTENT_RED_STORE_BLIND",
    "Developer red arm of the picture drill's arms that come back to a server (the CLIENT): never set. The store of kept files "
    "answers as holding nothing, so every file is asked for again, and the drill must say FAIL.")
CFG_FLAG(content_red_store_hash_off, "content_red_store_hash_off", "dev", false, "VOTVCOOP_CONTENT_RED_STORE_HASH_OFF",
    "Developer red arm of the picture drill's damaged-file arm (the CLIENT): never set. The bytes of a kept file are not hashed "
    "against its name, so a damaged file reaches the picture's own check, and the drill must say FAIL.")
