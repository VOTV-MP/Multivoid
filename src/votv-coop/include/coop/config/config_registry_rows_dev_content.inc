// coop/config/config_registry_rows_dev_content.inc -- the [dev] rows of the object-content lane's drill (coop/dev/content_proof):
// the hostile arm's selector, the host's cap knob, the clients' two hold knobs and the red arms. The drill row itself,
// `content_drill`, is in config_registry_rows_dev_probes.inc beside the measure arms. Included by
// config_registry_rows_dev_siblings.inc. The entry forms are config_registry_rows.inc's. Each red arm is set on the peer the row names and never in play; each makes ONE rule of the
// lane fail at an event the leg that judges that rule waits for, and that leg says FAIL.

CFG_ENUM(content_hostile, "content_hostile", "dev", "off",
    "off|nonholder|ihdr|interlace|trailing|ancillary|grammar|secondboard|decode|revoked|reach", "VOTVCOOP_CONTENT_HOSTILE",
    "Arm of content_drill=hostile_wb (BOTH peers, the same value; one client; each arm is its own life): what the client sends "
    "the host and what the host must do. nonholder: a valid picture from a peer holding no claim is refused as not the writer and "
    "the host's board is sent back. ihdr: a picture whose header names another resolution than the board's is a strike. "
    "interlace: an interlaced PNG is a strike. trailing: bytes after the last chunk are a strike. ancillary: a chunk the game's "
    "encoder never writes is a strike. grammar: three pictures that are not a PNG end the client (MV-H39). secondboard: a claim "
    "of a second board is refused by the claim class. decode: five pictures that pass the structure walk and fail to decode, the "
    "fifth a strike. revoked: a picture sent after the host ended the holder's claim is refused as not the writer. reach: the "
    "client is moved to the base bed, more than 8 m from the board, and claims it and sends its picture: the claim is refused by the "
    "class's validator (reason unknown class) and the picture at the admit, as out of reach.")
CFG_INT(wb_cap_sec, "wb_cap_sec", "dev", 0, 0, 3600, "VOTVCOOP_WB_CAP_SEC",
    "Developer knob of the content drill's cap leg (the HOST, read at boot): the whiteboard class's age cap in seconds, in place "
    "of the product's 300. 0: the product's number.")
CFG_FLAG(content_claim_off, "content_claim_off", "dev", false, "VOTVCOOP_CONTENT_CLAIM_OFF",
    "Developer red arm of the claim leg (the CLIENT): never set. A pen-down on a board another peer holds is not cancelled, and the "
    "leg says FAIL on the pen-down that ran.")
CFG_FLAG(content_cross_off, "content_cross_off", "dev", false, "VOTVCOOP_CONTENT_CROSS_OFF",
    "Developer red arm of the cross leg (the CLIENTS): never set. The lane ignores the loss of a crossing claim, so the loser's "
    "picture is sent, and the leg says FAIL on the host's refusal of it.")
CFG_FLAG(content_claimjoin_off, "content_claimjoin_off", "dev", false, "VOTVCOOP_CONTENT_CLAIMJOIN_OFF",
    "Developer red arm of the claimjoin leg (the HOST): never set. The claim replay to a joiner leaves out the whiteboard's keys, "
    "and the leg says FAIL when the board's picture reaches the joiner with no claim row before it.")
CFG_FLAG(content_holder_off, "content_holder_off", "dev", false, "VOTVCOOP_CONTENT_HOLDER_OFF",
    "Developer red arm of the hostile_wb arms nonholder and revoked (the HOST): never set. The host does not ask whether the "
    "sender holds the board's claim, and the leg says FAIL on the picture it applied.")
CFG_FLAG(content_cap_off, "content_cap_off", "dev", false, "VOTVCOOP_CONTENT_CAP_OFF",
    "Developer red arm of the cap leg (the HOST): never set. The whiteboard class has no age cap, and the leg says FAIL on the "
    "holder's picture that applies with no end request before it.")
CFG_FLAG(content_one_per_slot_off, "content_one_per_slot_off", "dev", false, "VOTVCOOP_CONTENT_ONE_PER_SLOT_OFF",
    "Developer red arm of the hostile_wb arm secondboard (the HOST): never set. A peer may hold several boards, and the leg says "
    "FAIL on the second board's grant.")
CFG_FLAG(content_reach_off, "content_reach_off", "dev", false, "VOTVCOOP_CONTENT_REACH_OFF",
    "Developer red arm of the hostile_wb arm reach (the HOST): never set. The whiteboard's reach judge says every client is "
    "within reach, and the leg says FAIL when the far client's claim is granted.")
CFG_FLAG(content_rev_off, "content_rev_off", "dev", false, "VOTVCOOP_CONTENT_REV_OFF",
    "Developer red arm of the handoff and paper_stale legs (the CLIENTS): never set. A pen-down, or a paper's open, is not held "
    "back while the host's copy is owed; handoff says FAIL on the pen-down that ran before the copy applied, paper_stale at the "
    "host's apply of the stale picture.")
CFG_FLAG(content_gate_open_off, "content_gate_open_off", "dev", false, "VOTVCOOP_CONTENT_GATE_OPEN_OFF",
    "Developer red arm of the handoff leg (the CLIENTS): never set. A copy that ended without applying does not open the "
    "pen-down gate, and the leg says FAIL on the pen-down it still cancels.")
CFG_FLAG(content_relay_raw, "content_relay_raw", "dev", false, "VOTVCOOP_CONTENT_RELAY_RAW",
    "Developer knob of the board leg, one meaning a role. On the CLIENT (the author): the picture it sends has its image data "
    "split into two chunks, which the structure walk allows and the game's encoder never writes, so its bytes differ from the "
    "host's re-encode of the same pixels. On the HOST it is the red arm: the host sends the client's bytes on and the leg says FAIL "
    "on the bytes the observer received. The green run sets it on the author only.")
CFG_FLAG(content_join_off, "content_join_off", "dev", false, "VOTVCOOP_CONTENT_JOIN_OFF",
    "Developer red arm of the claimjoin leg (the HOST): never set. A joiner is announced the boards newer than its save and is "
    "sent none, and the leg says FAIL when its send set is drained with an owed board never sent.")
CFG_FLAG(content_structure_off, "content_structure_off", "dev", false, "VOTVCOOP_CONTENT_STRUCTURE_OFF",
    "Developer red arm of the hostile_wb arm ancillary (the HOST): never set. The structure walk passes every picture, and the "
    "leg says FAIL when the decoy reaches the decoder and is applied.")
CFG_FLAG(content_strike_off, "content_strike_off", "dev", false, "VOTVCOOP_CONTENT_STRIKE_OFF",
    "Developer red arm of the hostile_wb arm grammar (the HOST): never set. Three strikes do not end the client, and the leg says "
    "FAIL on the picture of its that applies after them.")
CFG_FLAG(content_dense_boards, "content_dense_boards", "dev", false, "VOTVCOOP_CONTENT_DENSE_BOARDS",
    "Developer knob of the content drill's share leg (the HOST): the boards it inks are filled with random pixels, which no encoder "
    "shrinks, so each capture is near the PNG bound (about 522,284 B) and the fan-out is as heavy as the layout lets it be. Off: the "
    "boards take random strokes, a few KB.")
CFG_FLAG(content_budget_off, "content_budget_off", "dev", false, "VOTVCOOP_CONTENT_BUDGET_OFF",
    "Developer red arm of the share leg (the HOST): never set. The lane runs unbudgeted: no picture waits for the egress budget, and "
    "the leg says FAIL when the joiner's Save runs past the 20% rule under the fan-out.")
CFG_FLAG(content_share_measure, "content_share_measure", "dev", false, "VOTVCOOP_CONTENT_SHARE_MEASURE",
    "Developer knob of the share leg (the HOST): the leg does not fail at the rejoin's 1.2x deadline. It says a Fact line every 10 s "
    "while the rejoin's Save streams (the ms since its begin and the bytes sent so far), and at the Save's end the full ratio as "
    "`MEASURE share.ratio`, then the leg's usual verdict. Off: the deadline fails the leg.")
CFG_INT(content_hold_claim_rows_ms, "content_hold_claim_rows_ms", "dev", 0, 0, 60000, "VOTVCOOP_CONTENT_HOLD_CLAIM_ROWS_MS",
    "Developer knob of the cross leg (the CLIENTS, read when the lane installs): a verdict row of the claims base for a whiteboard "
    "key (`wb_`) waits this many ms before this client's mirror applies it, so two pen-downs that go out together meet the host "
    "against an empty table and truly cross. Each held row and its release is logged by key. 0: no hold.")
CFG_INT(content_hold_copy_ms, "content_hold_copy_ms", "dev", 0, 0, 60000, "VOTVCOOP_CONTENT_HOLD_COPY_MS",
    "Developer knob of the handoff and paper_stale legs (a CLIENT): the host's copy of a picture waits this many ms before it is applied, so the "
    "host's free of the board arrives first and a pen-down made at the free meets the gate. Each held copy and its release is "
    "logged by board key. 0: no hold.")
CFG_ENUM(content_new_paper_red, "content_new_paper_red", "dev", "off", "off|birth|early|record", "VOTVCOOP_CONTENT_NEW_PAPER_RED",
    "Developer red arms of the paper_new leg (every peer, the same value), never set in play; each must make it FAIL. birth: the paper a "
    "client's pencil makes is not told to the host. early: it is claimed at once, before the host has it. record: its save record goes to "
    "the host, whose copy then takes a place in the list of drawings that belongs to another paper.")
CFG_FLAG(content_paper_kind_off, "content_paper_kind_off", "dev", false, "VOTVCOOP_CONTENT_PAPER_KIND_OFF",
    "Developer red arm of the paper drill (the peer the drill names, usually the HOST): never set. Kind 2, the drawable paper's picture, "
    "is not registered on this peer: it admits no paper picture and sends none, so a drawing never reaches the remote copy and the "
    "leg says FAIL at the drawer's send end and the remote's settle.")
