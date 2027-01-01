// coop/config/config_registry_rows_dev_desk.inc -- the [dev] rows of the signal workstation's drills (the desk's verbs
// and crossings, the drives, the towers, the ping, the download, the laptop and the power grid). Included by
// config_registry_rows_dev.inc at the place the rows stood, as _dev_swinger.inc is, so each row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_STRING(desk_verb_drill, "desk_verb_drill", "dev", "", "VOTVCOOP_DESK_VERB_DRILL", false,
    "Drill (BOTH peers): the main desk's save family pressed by the client through its own input. run: the host "
    "arms a caught signal formed from a sky signal's object, downloaded and detected, and the client, walked to the "
    "desk, presses SAVE; then DELETE on a second one, the deck's send on the saved row, the deck's drive button "
    "both ways and the refiner's upload, then the refiner's start, its stop, a start the host completes and one at "
    "level 2 whose completion is the last level's. Both peers count the game's own entries into the functions those "
    "branches call; the host says it entered them, the client that it entered none, that its refiner never latched, "
    "that SAVE's and each completion's gloss and the last level's processed point reached its profile and the row "
    "its photo. join: the host decodes on its refiner and saves a row as the client joins; the client finds the row "
    "with its photo, and its restore of the decode refused, mirroring the host's. Lines tagged [DESK-VERB-DRILL]; "
    "'client DONE PASS|FAIL' ends it; ABANDONED is a step that could not run.")
CFG_STRING(desk_crossing_drill, "desk_crossing_drill", "dev", "", "VOTVCOOP_DESK_CROSSING_DRILL", false,
    "Drill (BOTH peers): the main desk's detection needle crosses on the host alone. run: two legs, planeteater's "
    "caught signal (its object renderer spawns the signal object fullyProcessed lives on) and looker_behind's; the "
    "host holds its needle just below 1 for three of its play cycles, then lets its step cross. The client says its "
    "own step never crossed, that it ran its desk's path after the step once, and on looker_behind that its autoSave "
    "body never ran while the host's saved the one row; at the crossing canDL holds on both, and on planeteater "
    "fullyProcessed. join: the host crosses on planeteater before the client's world is ready; the client relays no "
    "catch of its own, reads the host's needle at 1, and finds canDL and fullyProcessed. Lines tagged "
    "[DESK-CROSSING-DRILL]; 'client DONE PASS|FAIL' ends it; ABANDONED is a step that could not run.")
CFG_STRING(drive_drill, "drive_drill", "dev", "", "VOTVCOOP_DRIVE_DRILL", false,
    "Drill (BOTH peers): the host gives a drive a row; a client's deviation on its copy must be put back at once, "
    "its eraser press must wipe the drive on the host and show here, a drive it spawns, takes out or throws must "
    "reach the host with its row, and its forged row on a drive it did not bring must be refused. "
    "run -- a drive the host spawns once a client is in its world; join -- a drive of the host's world, written "
    "while a joiner loads it; obs -- run's steps, begun once two clients stand in the world, the second (the rig's "
    "observer) only watching the drive lane. Lines tagged [DRIVE-DRILL]; the host's DONE line ends it.")
CFG_STRING(tower_drill, "tower_drill", "dev", "", "VOTVCOOP_TOWER_DRILL", false,
    "Drill (BOTH peers): the coordinate towers. run: once the client stands in its world, the host breaks the "
    "drill's tower (the one nearest the alpha base) on its own dice and opens its panel; the client presses a "
    "puzzle button and pulls a blown fuse from where it stands, both refused out of reach and the pulled fuse "
    "reaped; then the host's player pulls a fuse, inserts one, presses a button, pulls the lever on the unsolved "
    "puzzle, solves it and pulls the lever again, and the client reads each change applied as the tower's own. "
    "join: the host breaks the tower as it hosts, and the joiner's tower reads the host's without a roll of its "
    "own. red, joinred: the controls, a client whose gates stand open and who applies no rows, as before the "
    "lane. The radio tower (every client arm walks to the tower with the director, then to its ladder's foot, "
    "mounts the ladder through its own use and climbs to the top, where the parts are within a use's reach; a "
    "refused mount or a short climb ends it ABANDONED): radioreach -- prints how far the climb ended from each "
    "part (a measurement, no verdict); radio -- the host scrambles its tower until it reads broken, the client "
    "reads the break, solves the puzzle with presses through the tower's own use and pulls the confirm lever, and "
    "the verdict is whether the host's tower and the client's copy both read whole; radiored -- radio with the "
    "client's gates open, which fails as the lane's first build did; radioreset -- the client pulls the reset "
    "lever: the host's cells must re-roll, this copy show them, and this copy's own roll be refused; radiojoin -- "
    "the host breaks its tower at its own world-ready, before the client joins, and the client's first row for the "
    "tower must already read broken; it then repairs as radio does; radiojoinred -- radiojoin with the client's "
    "gates open, which fails as the break never reaches its copy; radioresetred -- radioreset with the gates open, "
    "which fails as the host's cells do not change (a re-roll that repeats the host's cells is pulled again, three "
    "times at most, then INCONCLUSIVE); radiofuse -- the host blows a fuse of its tower and keeps it whole, the "
    "client pulls that fuse, the host hands it a good one, the client inserts that into the emptied slot (needs "
    "difficulty 2 or more), and the host's slot must read good; with the row tower_fuse_hand set on both peers "
    "the host hands none and the client takes a good fuse into its own hold slot, as a player takes one out of the "
    "inventory, and inserts that; radiofusered -- radiofuse with the gates open, which fails "
    "naming the host's slot left unchanged; radiofusesametick -- the client pulls the blown fuse, takes a good one into its hand and inserts it in the same tick, which the host must take (the client row hand_announce_off turns the announce off and the arm must FAIL); radiofuseforge -- the client pulls the blown fuse, then sends an insert of that slot with no fuse ever held (a forged request), which the host must refuse (the host row hand_spend_drill turns its judge off and the arm must FAIL). The repair arms want the game rule enableLightsOut on, or the tower "
    "has no puzzle to press (radio then prints lightsout=0). radiostolen -- the stolen radio tower: once the client "
    "stands in the host's world the host fires the event through the game's own spawn (radiotowerPoof_C) and, when "
    "its own tower reads hidden, says so in the lobby chat; at that line the client's tower must read hidden too, "
    "from the host's row bit; radiostolenjoin -- the host fires the event at its own world-ready, before the "
    "client joins, and the joiner's first row for the tower must already carry the bit and its tower read hidden "
    "(the two arms need no climb and no walk). The red of both is the host row tower_stolen_send_off. Lines "
    "tagged [TOWER-DRILL]; the client's DONE line ends it.")
CFG_FLAG(tower_stolen_send_off, "tower_stolen_send_off", "dev", false, "VOTVCOOP_TOWER_STOLEN_SEND_OFF",
    "Developer red arm of the tower drill's stolen-tower arms (radiostolen, radiostolenjoin): never set, and on the "
    "HOST only. The radio tower's row does not carry the host's hidden state (kFuseTowerStolen), as before the lane, "
    "so a client's tower stands while the host's is hidden and the arm must FAIL.")
CFG_STRING(desk_ping_drill, "desk_ping_drill", "dev", "", "VOTVCOOP_DESK_PING_DRILL", false,
    "Drill (BOTH peers): a client's ping is rolled on the host. run: the client walks to the main desk, enters the "
    "coordinates screen, commits a triangle and presses its coord_ping key on the game window; legs: miss (a clear "
    "sky), catch (the host's fixture signal under the triangle), busy (a second verdict right behind the catch's). "
    "The client says its gatherSignal was entered and never ran, the host's failure line reached its log once, the "
    "catch is on its profile and desk, and the busy verdict came back refused; the host that it rolled two, caught "
    "the second without counting it as its own, relayed it as the client's, and refused the third. Every peer that "
    "does not ping (the host, and a second client under --observer) also reads its own desk: the first edge line's "
    "alpha must pass 0.5 at stage 0 and the first inner line's at stage 1 with coord_isPing clear, and all four "
    "values must read 0 after the scan's ending; a second client says observer PASS|FAIL per scan, and observer DONE "
    "once the first client, which leaves the desk before its DONE, has left it. observed: the same, but the client "
    "starts only once the observer in slot 2 is ready (rig --observer), and the observer must judge both scans, the "
    "miss and the catch; under run one judged scan passes. Lines tagged [DESK-PING-DRILL]; 'client DONE' ('observer "
    "DONE' under --observer) ends it; ABANDONED is a step that could not run.")
CFG_STRING(download_drill, "download_drill", "dev", "", "VOTVCOOP_DOWNLOAD_DRILL", false,
    "Drill (BOTH peers): the host arms and resets its download five times; the client must replay each once with the "
    "host's values (formDownload's body once an arm, one reset line a reset, the reset clean) and have its own "
    "arm and reset refused. run -- once a client is in its world; join (with --rejoin and --rejoin-marker "
    "'[DOWNLOAD-DRILL] client LIFE 1 DONE') -- an arm while the client's first life is in, then in the rejoiner's "
    "window a reset, a second catch and its arm, which it must end armed on. Lines tagged [DOWNLOAD-DRILL]; the "
    "client's DONE line ends it.")
CFG_STRING(laptop_drill, "laptop_drill", "dev", "", "VOTVCOOP_LAPTOP_DRILL", false,
    "Drill (BOTH peers): the laptop's disc slot is the host's and its file edits land on the disc they were made on. "
    "run: the client inserts a disc and edits its files before the host answered the claim, ejects it, inserts a "
    "second; the host ejects that one ahead of the client's next edit, then a batch and a canonical of the ejected "
    "disc, each on its old generation, must land nowhere. join: the host inserts a disc and adds a buffer row while "
    "a joiner loads, and the joiner's laptop must hold both. Lines tagged [LAPTOP-DRILL]; the client's DONE line "
    "ends it.")
CFG_STRING(grid_drill, "grid_drill", "dev", "", "VOTVCOOP_GRID_DRILL", false,
    "Drill (BOTH peers): the power grid, arm by arm. run: the client presses the panel's light lever, the host "
    "breaks the drill's generator (the one nearest the panel), the client's Activate press from where it stands is "
    "refused beyond reach, and the host's own repair reaches the client. puzzle: the host's puzzle and inputs reach "
    "the client, whose own input from out of reach rolls back. puzzlesolve: the client, walked beside the generator, "
    "solves its puzzle and presses Activate, which the host takes; puzzleflood: from there it sends 40 inputs at "
    "once, which the host must take within its rate for inputs, its rows coalesced. upgrade: from there an "
    "install op with no "
    "insert behind it is refused, nothing refunded, the client's install is taken, and a refused one is refunded; with "
    "the row grid_upgrade_hand set on the client, each install uses an upgrade in its own hold slot; upgradedouble: that, then a second install op of the same hold, which the host must refuse; upgradesametick: an upgrade taken into the hand and installed in the same tick, which the host must take. "
    "upgraderepair: the client installs one upgrade, the host breaks the generator, the client solves its puzzle and "
    "presses Activate, and 20 s after the repair both peers must still read the upgrade and its mesh; upgraderepairred "
    "installs nothing and must fail on level 0; upgraderepairlossred has the host take the upgrade off its own "
    "generator after the repair, and both peers' verdicts must fail. "
    "page: the client, at the base computer, clicks the download breaker on its page and walks away before the page "
    "flips it, which the host must take, then clicks again from out of reach, which it must refuse. "
    "join, lockout, lockjoin: the blackout at a join, the desk virus's lockout. red, puzzlered: the "
    "controls (the rows applied raw, no puzzle written). Lines tagged [GRID-DRILL]; the "
    "client's DONE line ends it.")
CFG_STRING(power_page_red, "power_page_red", "dev", "", "VOTVCOOP_POWER_PAGE_RED", false,
    "Developer red arm (the CLIENT): noclick -- a click on the computer's breaker page is not sent to the host, so a "
    "breaker clicked at the computer is refused once the player has walked out of reach before the page flips it: "
    "grid_drill=page must FAIL on 'the host refused a click made at the computer'.")
CFG_FLAG(tower_fuse_hand, "tower_fuse_hand", "dev", false, "VOTVCOOP_TOWER_FUSE_HAND",
    "Drill (BOTH peers, tower_drill=radiofuse): the client inserts a fuse taken into its own hold slot, as a player takes "
    "one out of the inventory, instead of the host's world fuse; the host hands none. The insert waits for the client's "
    "own hold announce to be queued.")
CFG_FLAG(grid_upgrade_hand, "grid_upgrade_hand", "dev", false, "VOTVCOOP_GRID_UPGRADE_HAND",
    "Drill (the client, grid_drill=upgrade and the repair arms): each install uses an upgrade taken into the client's own "
    "hold slot, as a player takes one out of the inventory, instead of the one the host handed over. The install waits for "
    "the client's own hold announce to be queued.")
CFG_ENUM(hand_spend_drill, "hand_spend_drill", "dev", "off", "off|hand_spend_unchecked|hand_spend_no_latch",
    "VOTVCOOP_HAND_SPEND_DRILL",
    "Developer red arms (the HOST): the judge of an item a client spends from its hand (coop/player/hand_spend). "
    "hand_spend_unchecked -- the hand's last held class is not checked, so tower_drill=radiofuseforge and "
    "grid_drill=upgrade must FAIL on a forged request taken with no item held; hand_spend_no_latch -- the use count of "
    "a hold is not kept, so grid_drill=upgradedouble must FAIL on the second request of one hold taken.")
CFG_FLAG(hand_announce_off, "hand_announce_off", "dev", false, "VOTVCOOP_HAND_ANNOUNCE_OFF",
    "Developer red arm (the CLIENT): the hooks on a fuse tower's and a generator's insert do not announce the held item "
    "ahead of the claim, as before they existed, so tower_drill=radiofusesametick and grid_drill=upgradesametick (an item "
    "taken up and inserted in one tick) must FAIL on the host's refusal. The host never reads it.")
CFG_FLAG(fuse_panel_converge_off, "fuse_panel_converge_off", "dev", false, "VOTVCOOP_FUSE_PANEL_CONVERGE_OFF",
    "Developer red arm (the CLIENT): a fuse tower's panel is never brought to the host's, neither on the host's row nor "
    "on the panel's finish notify, so tower_drill=run's leg 'the host's panel opened here' must FAIL. The host never "
    "reads it.")
CFG_ENUM(seat_ragdoll_device, "seat_ragdoll_device", "dev", "laptop", "laptop|desk|sat", "VOTVCOOP_SEAT_RAGDOLL_DEVICE",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL): the device the acting peer enters before it is knocked down or "
    "leaves -- the laptop, the desk's coordinates screen or the SAT console.")
CFG_ENUM(seat_ragdoll_who, "seat_ragdoll_who", "dev", "client", "client|host", "VOTVCOOP_SEAT_RAGDOLL_WHO",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL): which peer enters the device and ragdolls; the other watches its "
    "claim, and the host reads what the actor leaves held.")
CFG_FLAG(seat_ragdoll_ping, "seat_ragdoll_ping", "dev", false, "VOTVCOOP_SEAT_RAGDOLL_PING",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL, the desk): the acting peer starts a ping before it ragdolls, as a "
    "player who faints mid-ping would; its machine keeps running after.")
CFG_FLAG(seat_ragdoll_exit, "seat_ragdoll_exit", "dev", false, "VOTVCOOP_SEAT_RAGDOLL_EXIT",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL): the acting peer leaves the device by the game's own exit instead "
    "of a ragdoll. With seat_ragdoll_ping (the host acting) the desk stays the pinger's, so its hold must stay held.")
CFG_FLAG(seat_ragdoll_stale, "seat_ragdoll_stale", "dev", false, "VOTVCOOP_SEAT_RAGDOLL_STALE",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL): the acting peer opens the device again in the step of its fall (or "
    "after its death), so the fall leaves its interface set and only the fall itself can free the claim (issue #61). "
    "occupancy_knockdown_off on both peers is its red.")
CFG_FLAG(seat_ragdoll_reclaim, "seat_ragdoll_reclaim", "dev", false, "VOTVCOOP_SEAT_RAGDOLL_RECLAIM",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL, the client acting): once the host reads the fallen client's claim "
    "free, the host enters the device itself and must be granted it.")
CFG_FLAG(occupancy_pinger_down_off, "occupancy_pinger_down_off", "dev", false, "VOTVCOOP_OCCUPANCY_PINGER_DOWN_OFF",
    "Developer (the host; the seat-ragdoll drill's red): a pinger knocked down keeps the desk claimed for its ping "
    "until the ping ends, as before the lane, so the drill's faint-mid-ping arm must FAIL.")
CFG_FLAG(occupancy_knockdown_off, "occupancy_knockdown_off", "dev", false, "VOTVCOOP_OCCUPANCY_KNOCKDOWN_OFF",
    "Developer (BOTH peers; the seat-ragdoll drill's red for seat_ragdoll_stale): a fall (a ragdoll or a death) releases "
    "no device claim -- the player's own tick keeps its open interface's claim and the host's end of a fallen player's "
    "claims never runs, as before the lane -- so a claim whose interface the fall left open stays held and the arm must "
    "FAIL.")
CFG_FLAG(seat_ragdoll_kill, "seat_ragdoll_kill", "dev", false, "VOTVCOOP_SEAT_RAGDOLL_KILL",
    "Drill (BOTH peers, VOTVCOOP_RUN_SEAT_RAGDOLL): the acting peer dies of a lethal hit (twice its max health through "
    "the game's own Add Player Damage) instead of ragdolling, so a client that dies mid-ping must free the desk too.")
CFG_FLAG(desk_short_off, "desk_short_off", "dev", false, "VOTVCOOP_DESK_SHORT_OFF",
    "Developer red arm of the desk short drill: never set. A short on this peer's desk is not announced: the host "
    "tells no client, and a client's own call is not cancelled and asks no host (it sparks its desk alone), so the "
    "other desk stays sound.")
CFG_FLAG(desk_short_replay_off, "desk_short_replay_off", "dev", false, "VOTVCOOP_DESK_SHORT_REPLAY_OFF",
    "Developer red arm of the desk short drill: never set. The host does not tell a joiner at its ready edge that "
    "its desk is shorting, so a rejoined client's desk stays sound.")
CFG_ENUM(desk_short_drill, "desk_short_drill", "dev", "off", "off|client|host|join", "VOTVCOOP_DESK_SHORT_DRILL",
    "Drill, the base computer's short circuit; set on BOTH peers, and VOTVCOOP_CAN_DIR on both. client -- the client's "
    "player walks beside the desk with the director and shorts it as a liquid's hit does; host -- the host's does; each peer must see "
    "its desk short and both power panels read the same changed mask: the host prints 'rig: VERDICT desk-short "
    "PASS|FAIL|INVALID' and 'desk-short: DONE on host'. join -- with the rig's --rejoin: the client leaves, the host "
    "keeps its desk shorting until the client's world is up again, and the rejoined client (second life: "
    "VOTVCOOP_DESK_SHORT_DRILL_REJOIN=1) must have had its desk shorted by the host at the ready edge: 'rig: "
    "VERDICT desk-short-join PASS|FAIL|INVALID' and 'desk-short: JOIN DONE on host'. Red arms: desk_short_off on the "
    "acting peer (client, host), desk_short_replay_off on the host (join). It MUTATES the world (the base goes on "
    "solar power). Run it on a fresh host world.")
CFG_ENUM(desk_dial_drill, "desk_dial_drill", "dev", "off", "off|turn|same|left", "VOTVCOOP_DESK_DIAL_DRILL",
    "Drill, the signal desk's polarity dial turned by the clients; set on EVERY peer. turn -- one client turns the "
    "dial by wheel notches (six up, a hold, six back to rest) three times, saying in the lobby chat where its own "
    "dial stopped; at each line the host's dial must be at rest and read that offset: 'rig: VERDICT desk-dial-turn "
    "PASS|FAIL|INVALID' and 'desk-dial: DONE on host'. same -- two clients (--clients 2): the first turns up and "
    "holds, the second turns down against it, and only the holder's turn may apply (the host's dial and the second's "
    "keep the holder's speed); then the first turns back to rest and the host and the second must both read rest, "
    "the host at the offset the first stopped at: 'rig: VERDICT desk-dial-same PASS|FAIL|INVALID'. left -- two clients: "
    "the first leaves the dial turning, then the host does, and each time the second, a few seconds on, must be able to "
    "turn it: 'rig: VERDICT desk-dial-left PASS|FAIL|INVALID'. Red arms: "
    "dial_handoff_off (turn), dial_holder_off (same), dial_idle_off (left). Lines tagged [DESK-DIAL].")
CFG_FLAG(dial_handoff_off, "dial_handoff_off", "dev", false, "VOTVCOOP_DIAL_HANDOFF_OFF",
    "Developer red arm of the dial drill's turn arm (EVERY peer): never set. A turning peer's stop sends no offset "
    "and lets its own go at once, as before the handoff, so the host's dial stops where its own integration of the "
    "speeds stopped and not where the turner's did, and the arm must FAIL.")
CFG_FLAG(dial_holder_off, "dial_holder_off", "dev", false, "VOTVCOOP_DIAL_HOLDER_OFF",
    "Developer red arm of the dial drill's same arm (EVERY peer): never set. The host holds no dial for anyone, as "
    "before the one-holder rule, so a second client's turn of the dial applies beside the first's and the arm must "
    "FAIL.")
CFG_FLAG(dial_idle_off, "dial_idle_off", "dev", false, "VOTVCOOP_DIAL_IDLE_OFF",
    "Developer red arm of the dial drill's left arm (the HOST): never set. A dial left turning stays its last turner's "
    "until its speed is 0 or that player leaves, as before, so nobody else can turn it and the arm must FAIL.")
CFG_FLAG(cap_label_repaint_off, "cap_label_repaint_off", "dev", false, "VOTVCOOP_CAP_LABEL_REPAINT_OFF",
    "Developer (BOTH peers; the cap-label drill's red): no refiner cap label repaint runs, whether from the wire, a "
    "join adopt or a module plug or unplug, as before the lane, so the drill must FAIL.")
CFG_FLAG(cap_label_install_repaint_off, "cap_label_install_repaint_off", "dev", false,
    "VOTVCOOP_CAP_LABEL_INSTALL_REPAINT_OFF",
    "Developer (the HOST; the cap-label drill's saved-world red): the desk lane's start apply, the one cap label "
    "repaint at install, does not run, so a host whose world was loaded from a save keeps its stale label and the "
    "drill's saved arm must FAIL.")
CFG_ENUM(cap_label_drill, "cap_label_drill", "dev", "off", "off|fresh|saved", "VOTVCOOP_CAP_LABEL_DRILL",
    "Drill, the refiner's cap label on two peers; set on BOTH peers, and VOTVCOOP_CAN_DIR on both. fresh -- the host "
    "prepares the cap at its third level with the Auto Processing module, the client joins, then each peer plugs, "
    "pulls and presses in turn and both labels must be the actor's: 'rig: VERDICT cap-label PASS|FAIL|INVALID', the "
    "FAIL at the step that failed. saved -- the host on its own loaded save (no --host-fresh), a client joins: the "
    "host's label must be its loaded desk's level and module's, and the client's the same after the join; a save "
    "whose desk holds no Auto Processing module is INVALID. Red arms: cap_label_repaint_off (every repaint, both "
    "peers), cap_label_install_repaint_off (the host, saved arm).")
CFG_FLAG(deskaudio_att_off, "deskaudio_att_off", "dev", false, "VOTVCOOP_DESKAUDIO_ATT_OFF",
    "Developer red arm of the desk audio probe (row deskaudio_probe): never set. A desk sound a peer pressed is replayed "
    "through the game's own falloff (att_default, audible to 155 m) instead of the near one, so the probe must say FAIL.")
CFG_FLAG(deskaudio_probe, "deskaudio_probe", "dev", false, "VOTVCOOP_DESKAUDIO_PROBE",
    "Probe (set on BOTH peers): once the client's desk stands the client presses a desk button; the host reads the "
    "played component at its replay ([DESKAUDIO]) and says 'rig: VERDICT deskaudio PASS|FAIL|INVALID': PASS when it is "
    "spatialized at the desk and holds the near falloff (full within 3 m, silent past 20 m), FAIL when it is not, "
    "overrides its attenuation, holds none or another reach, or sits away from the desk, INVALID when no replay came "
    "or a read failed. Red arm: deskaudio_att_off.")
CFG_FLAG(deck_row_drill, "deck_row_drill", "dev", false, "VOTVCOOP_DECK_ROW_DRILL",
    "Drill (BOTH peers; one client; the desk's deck on): a deck play that comes before its saved row waits for the row. The host "
    "saves a signal and plays it at once, so the play leaves ahead of the row's next send; the client says whether its deck "
    "sounded once the row was there. rig: VERDICT deck_row PASS when it did, FAIL when it did not, INVALID when the row came "
    "first or a step ended on no event. Red: deck_row_wait_off (client).")
CFG_FLAG(deck_row_wait_off, "deck_row_wait_off", "dev", false, "VOTVCOOP_DECK_ROW_WAIT_OFF",
    "Developer red arm of the deck row drill (the CLIENT): never set. A deck play that comes before its saved row is dropped, "
    "not held: the drill must say FAIL.")
