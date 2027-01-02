// coop/config/config_registry_rows_dev_probes.inc -- the [dev] diagnostic probes and censuses that sat
// together in the dev row list, moved in their order: the place/birth key probe, the spawn match probe, the lifetime
// trace, the store readout, the hotbar icon readout, the heap, drone and pile probes, the performance probe and its
// variants, the light probes and census, the script gate log, the RNG roll census and the leak probe. Included by
// config_registry_rows_dev.inc where they stood, so each row keeps its place in every expansion of the list. The
// entry forms are config_registry_rows.inc's.

CFG_FLAG(prop_birth_key_probe, "prop_birth_key_probe", "dev", false, "VOTVCOOP_PROP_BIRTH_KEY_PROBE",
    "Diagnostic probe (both roles): the place/birth seam -- how many drain ticks the save Key takes "
    "to restore after a spawn, and which of the seven drain exits each pending spawn leaves by; and "
    "every keyed prop it saw born that a script then destroys, with the session's state at the "
    "destroy, even with no session. The drain exits are the client's; the host places through a "
    "different path.")
CFG_FLAG(impact_damage_probe, "impact_damage_probe", "dev", false, "VOTVCOOP_IMPACT_DAMAGE_PROBE",
    "Diagnostic probe (both roles): one line per call of a prop's impactDamage -- the damage, the actor argument "
    "(its class, whether it is this machine's own player, a remote player's puppet, or a prop this machine "
    "authors), the owner prop with its key, whether the call is a reflected one of ours, and who called it. "
    "At most 400 lines a session, the rest counted. Observe only: it never cancels a call. Off, no watch is "
    "registered.")
CFG_FLAG(feedback_probe, "feedback_probe", "dev", false, "VOTVCOOP_FEEDBACK_PROBE",
    "Diagnostic probe (every peer to be read): one line per hint (lib_C::addHint) and per 2D sound "
    "(GameplayStatics::PlaySound2D) this peer makes -- the role (host, client or solo), the hint's text or the "
    "sound asset's name, and the script function that began the call. Says where a verb run for another player "
    "shows its feedback. At most 20 lines a second, the drops counted. Observe only: it never cancels a call. "
    "Off, nothing is registered. Lines tagged [FEEDBACK-PROBE].")
CFG_FLAG(kerfur_seat_probe, "kerfur_seat_probe", "dev", false, "VOTVCOOP_KERFUR_SEAT_PROBE",
    "Diagnostic probe (every peer to be read): one line per call of kerfurOmega_C::actionName (the Omega, the "
    "action name, the calling Blueprint function or none, whether the call is a reflected one of ours) and per "
    "call of mainPlayer_C::useSelectedAction (the player, whether it is this machine's own, the actor the "
    "interaction trace hit, the radial's selected index). Says which seat sees a kerfur command on the radial "
    "press and on a reflected call. First 200 lines of each, the rest counted. Observe only: it never cancels "
    "a call. Off, no watch is registered. Lines tagged [KERFUR-SEAT].")
CFG_FLAG(requester_feedback_off, "requester_feedback_off", "dev", false, "VOTVCOOP_REQUESTER_FEEDBACK_OFF",
    "Developer red arm: never set. A requester-feedback scope on the host does nothing, so the hint, glossary entry "
    "and 2D sound a verb the host runs for a client makes show on the host again and nothing is routed to the "
    "client: the exerciser's client must show no hint.")
CFG_FLAG(requester_feedback_exercise, "requester_feedback_exercise", "dev", false, "VOTVCOOP_REQUESTER_FEEDBACK_EXERCISE",
    "Developer exerciser (host): once a client is world-ready, the host opens a requester-feedback scope for slot 1 "
    "and raises one fixed hint (type 1) inside it. The host logs [REQUESTER-FEEDBACK] routed hint type=1 to slot 1 "
    "and shows none; the client logs [REQUESTER-FEEDBACK] told hint. Once a session. With requester_feedback_off "
    "the host shows it instead. Lines tagged [RF-EXERCISE].")
CFG_FLAG(spawn_match_probe, "spawn_match_probe", "dev", false, nullptr,
    "Diagnostic probe: the OnSpawn fuzzy-match candidate set -- every same-class prop inside the "
    "30 cm radius with its slot, distance, own key and mirror binding, plus a watch that reports a "
    "destroy landing on an adopted actor. Walks the whole object array per fuzzy spawn while on.")
CFG_FLAG(eid_lifetime_trace, "eid_lifetime_trace", "dev", false, nullptr,
    "Diagnostic trace: entity-id lifetimes (mint/adopt/destroy).")
CFG_FLAG(live_store_readout, "live_store_readout", "dev", false, nullptr,
    "Diagnostic readout: the live GObjStack container store.")
CFG_FLAG(hotbar_icon_probe, "hotbar_icon_probe", "dev", false, "VOTVCOOP_HOTBAR_ICON_PROBE",
    "Diagnostic readout: the quick-slot bar at world load -- the slot widget arrays, the "
    "prop-icon name table and texture cache, the carried count, and per slot which texture is bound "
    "to its `tex` parameter. Logs on change, so a settled bar is silent. The env twin exists because "
    "the question is whether the bar loses the race on ONE peer or both, which an ini-only row "
    "cannot arm in a single run.")
CFG_FLAG(heap_probe, "heap_probe", "dev", false, nullptr,
    "Diagnostic probe: process heap usage.")
CFG_FLAG(drone_probe, "drone_probe", "dev", false, nullptr,
    "Diagnostic probe: delivery drone state.")
CFG_FLAG(drone_probe_drive, "drone_probe_drive", "dev", false, nullptr,
    "Diagnostic probe: drive the delivery drone (test driver).")
CFG_FLAG(pile_dup_probe, "pile_dup_probe", "dev", false, nullptr,
    "Diagnostic probe: pile duplicate/identity mismatches.")
CFG_FLAG(perf_probe, "perf_probe", "dev", false, "VOTVCOOP_PERF_PROBE",
    "Performance probe: per-frame subsystem timing lines, the reflected-call rate and the ParamFrame allocation rate. The env twin exists so a launcher can arm BOTH peers for one run: an ini-only dev row has to be edited per install, which is how a perf number ends up measured on one peer and assumed on the other.")
CFG_FLAG(perf_probe_selftime, "perf_probe_selftime", "dev", false, nullptr,
    "Performance probe: self-time breakdown variant.")
CFG_FLAG(perf_probe_dispatch, "perf_probe_dispatch", "dev", false, "VOTVCOOP_PERF_PROBE_DISPATCH",
    "Performance probe: count every ProcessEvent dispatch (PE/s, game-thread share, our share). OFF by default -- gameplay dispatches ~170k/s across several threads, so this is a shared-atomic RMW on a contended cache line at that rate. Leave it off whenever the number being measured is what the mod itself costs; the 1 Hz fps line does not need it.")
CFG_INT(perf_probe_resdrop, "perf_probe_resdrop", "dev", 0, 0, 3600, nullptr,
    "Performance probe: after N 1 Hz samples, collapse render resolution (r.ScreenPercentage 25) to separate a GPU-bound frame from a CPU-bound one.")
CFG_INT(perf_probe_bypass, "perf_probe_bypass", "dev", 0, 0, 3600, nullptr,
    "Performance probe: after N samples, arm the transparent ProcessEvent bypass for 5 s (separates our dispatch-path cost from everything else about our presence).")
CFG_INT(perf_probe_statunit, "perf_probe_statunit", "dev", 0, 0, 3600, nullptr,
    "Performance probe: after N samples, issue `stat unit` + r.VSync 0 + t.MaxFPS 0. OFF by default because enabling any UE4 stat turns on FThreadStats collection engine-wide -- an instrument that changes the frame it measures. The delay exists so the samples before it are the uninstrumented baseline and the step across this line IS the instrument's own cost.")
CFG_FLAG(lightswitch_probe, "lightswitch_probe", "dev", false, "VOTVCOOP_LIGHTSWITCH_PROBE",
    "Diagnostic probe: light switch interactions + the light-group apply selftest. MUTATES the world (one-shot synthetic use()) -- never enable it on two peers at once. The env var exists so `mp.py lightgroup` can arm it: an ini-only dev row is unreachable to every launcher, which is how this selftest went unrun after a refactor.")
CFG_FLAG(lightgroup_census, "lightgroup_census", "dev", false, "VOTVCOOP_LIGHTGROUP_CENSUS",
    "Diagnostic census: per-key light GROUP state (isActive / active gate / buffIsActive) + switch A. Read-only; enable on BOTH peers and diff by key. It has an environment twin so a run can turn it OFF as its named variable: it dumps a line per group on a period, and any measurement of a per-frame or per-second effect has to be able to rule that out.")
CFG_FLAG(script_gate_log, "script_gate_log", "dev", false, nullptr,
    "Diagnostic logging for the script-body gate's consumers (the kerfur form assembler's per-verb lines).")
CFG_FLAG(rng_roll_census, "rng_roll_census", "dev", false, nullptr,
    "Diagnostic census: RNG roll sites.")
CFG_FLAG(server_breaker_census, "server_breaker_census", "dev", false, "VOTVCOOP_SERVER_BREAKER_CENSUS",
    "Diagnostic census (BOTH peers): every 30 s the server breaker's inputs in one line (its ticker, the game mode byte, the difficulty, the day, the server list against the live boxes, the broken count against the boxes actually broken), and a line per breakServer, fix and break_type. Read-only.")
CFG_FLAG(leak_probe, "leak_probe", "dev", false, nullptr,
    "Diagnostic probe: object/memory leak counters.")
CFG_INT(pause_menu_probe, "pause_menu_probe", "dev", 0, 0, 4, "VOTVCOOP_PAUSE_MENU_PROBE",
    "Probe (BOTH peers): the pause menu opened through its own enterPause and closed through resume, three times. "
    "1: the widget tree to depth 4 and whether the third open rebuilt it, the frame time with the menu closed "
    "and open, and on a client the pause held for a window (wire counters and hotkey state; its host runs 4). "
    "2: adds rows built inside the open menu (12, then 100: build time, rebind cost, frame time scrolled) and "
    "the settings screen's row class. 3: adds a click and a slide bound to a native function an interceptor swallows, "
    "pressed the way the engine broadcasts them, and how enterPause and resume are reached from the Escape event. "
    "4 (host only): watches the client's pause window and logs its own counters. "
    "Prints pmprobe lines, then pmprobe DONE or pmprobe FAIL.")
CFG_ENUM(mod_settings_drill, "mod_settings_drill", "dev", "off", "off|menu|pause|binds|binds_pause|profile|headers|pictures|nameplates|menuline|server|guestrules|page|chat|chateditor|refused|closed|closedguest", "VOTVCOOP_DEV_MOD_SETTINGS_DRILL",
    "Drill (one peer, drill_cursor on). menu (solo, at the main menu): opens the game's settings screen through the main "
    "menu's own Settings handler and changes four of the mod's rows (a checkbox, a float slider, a combo, a text row) with "
    "posted mouse messages and keys, presses Apply and judges that the config holds each new value, each row's subscriber "
    "was told and the game's settingsCopy stayed byte-identical; then changes a row and presses Back and judges that the "
    "config still holds the old value and the next open shows it; then presses Reset and judges that the check and slider "
    "rows read their defaults and the text row and the address combo keep theirs. Every row is written back before the verdict. Ends "
    "on 'rig: VERDICT mod-settings'. pause (in a "
    "gameplay world): the drill opens the pause menu with the player's Escape event, presses its Settings button and logs "
    "the ui_settings_C that is shown, and whether the sections were built and filled in it; ends on 'rig: VERDICT "
    "mod-settings-pause'. binds (solo, at the main menu): presses Settings and Binds, gives the push-to-talk row a key, "
    "presses its reset and the game's own Reset and the Binds screen's Back, and judges that the config and the row hold "
    "each key, the game's input mappings never changed, our rows are listed after the game's gen and the script-gate hold "
    "was given back; ends on 'rig: VERDICT mod-settings-binds'. binds_pause (in a gameplay world): the same legs from the "
    "pause menu, ending on the Binds screen's Back, Binds again and a posted Escape, and judges that the hold was given "
    "back once the pause menu has closed. profile (solo, at the main menu): presses Settings, waits until every listed skin's "
    "picture is baked and checks each file, opens the Profile section's skin list with a posted click and picks another skin, picks "
    "the name colour combo's Default, presses Apply and judges that the local body wears the skin, the ini holds it and the name "
    "colour row reads the colour, then picks a skin again and presses Back and judges that nothing was written; ends on 'rig: "
    "VERDICT mod-settings-profile'. headers (solo, at the main menu): presses Settings, folds each of the mod's sections "
    "through its header's own press, judges that the screen holds the rows in the table's sections and order, that the Help section's "
    "other mods row lists the census's mods (hidden with none), that [Write a report] opens the report window (closed at "
    "once) and that [Open folder] asks for the settings file (the drill's stand-in opens no window), "
    "scrolls the game's last sections and the mod's into view together, gives the first "
    "header a text no view holds and judges that the cut check calls it cut (INVALID when it does not), puts the header's "
    "text back, and judges that no header begins with the page button's word (Multiplayer, or its translation), "
    "reads as the section was built and is not cut (the width its text asks for fits the width "
    "it is painted in and the settings view); ends on 'rig: VERDICT mod-settings-headers' as soon as that is judged, naming "
    "the language the game started in. pictures (solo, at the main menu): presses Settings and says 'rig: SHOT "
    "section-<name>' for each of the mod's sections with its header at the top (-2 and on while it goes on below the view); "
    "it judges nothing and ends on 'rig: VERDICT mod-settings-pictures', PASS with the counts of sections and pictures, or "
    "INVALID naming a section it could not picture or that passed the page cap. "
    "nameplates (solo, at the main menu): opens Settings and judges the Multiplayer: Nameplates section: under "
    "each style but Custom its Custom rows are closed and show that style's values, nothing they do is staged, Custom opens them "
    "on their stored values, Customize stages the shown style's rows and switches to Custom, Back drops it and writes "
    "nothing, the preview plate's health element follows each pick (also on the screen opened again), a second Copy then Apply stores "
    "the copy, and the game's Reset puts the style at minimal and keeps the Custom rows; under Off the preview holds no plate "
    "and says so, and a picked size builds the preview again at that size; the style, the size and the Custom rows end at "
    "their defaults; "
    "a red step inside the run turns the gate's seam on and the drill's own check must see a closed row staged; it takes the pictures "
    "settings-nameplates-hud and settings-nameplates-custom (the health a number placed with the stats); ends on 'rig: VERDICT mod-settings-nameplates'. "
    "menuline (solo, at the main menu, booted with multiplayer_menu_off=1): presses Start game and judges that our Join a game "
    "line is absent and the host bar stands, then flips the row off and on and judges that the line follows, turns "
    "ui.hide_thanks on and off and judges that the thanks roll leaves and returns while the version label stays, and opens "
    "the server browser by its own call; ends on 'rig: VERDICT mod-settings-menuline'. "
    "server (host and client of one session, in a world; each starts at its session's milestone, and the client is launched after the "
    "host's 'server: HOST HALF DONE'): opens the pause menu's Settings and judges the host's rows (Hosting, "
    "Co-op rules, Voice range): at the host every hosting row is shown and enabled, a put follows into the open screen and "
    "stops following with the subscriber off, Reset all leaves them; at the client none is shown and the Hosting and Co-op "
    "rules areas are hidden (the control finds them with the state function off), a direct write and a sent ServerSetting leave "
    "the session's value, the search finds only rows of ours and the lucky button changes none; takes the pictures server-host "
    "and server-client; ends on the client's 'rig: VERDICT mod-settings-server'. "
    "guestrules (host and client of one session, in a world, drill_cursor on both): the guest's Settings with no right "
    "show no rule row; the host grants the rights and the guest moves all the rules and presses Apply; a row moved under "
    "him, a right taken and given, `multivoid.*` with three refused lines, a join again and the game's end follow; ends on "
    "the guest's 'rig: VERDICT mod-settings-guestrules' PASS, or either peer's FAIL or INVALID. page (solo, at the main menu, "
    "drill_cursor on): every press by the cursor -- Settings (the game's list shown), the Multiplayer button (ours), a check box "
    "of ours, the button back and again (the staged value held), the search box (our rows filter and return), Back, Settings "
    "once more (the game's page); takes the pictures settings-page-game and settings-page-ours; ends on 'rig: VERDICT "
    "mod-settings-page'. refused (solo, at the main menu, posts no click): opens Settings, stages a colour that is none "
    "and a port past the range, presses Apply and judges that the foot names both rows with what they take, in the table's "
    "order, that both boxes and rows are as they were, and that the game's hover sentence returns when the page changes; takes "
    "the picture settings-refused; ends on 'rig: VERDICT mod-settings-refused'. "
    "chat (at the main menu, or in a hosted world at a peer of role host): both chat rows of Co-op rules stand; a pick "
    "writes nothing before Apply, Apply writes the server's chat.json and in a session sets the running table, Back drops "
    "a pick, Reset all leaves the choice, and an own table is written over an own table too; the file and the install's "
    "rows are put back; ends on 'rig: VERDICT mod-settings-chat'. chateditor (where chat runs): [Set up...] opens the "
    "channel editor on Role play; a channel is added, named and given a sign, the sentences are read, the picture "
    "chat-editor is taken, a second 'Everyone' puts Done off with the fault said, the name is mended, Done stages and Apply "
    "writes the server's chat.json; the file and the rows are put back; ends on 'rig: VERDICT mod-settings-chateditor'. closed "
    "(solo, at the main menu, posts no click): picks what closes or hides another row (the game's sound against Speakers, the "
    "talk mode against the activation level, the nameplate style, each of the host's Messages rules) and judges that the row "
    "under it closed or hid, said why under the pointer and opened again; takes the pictures settings-closed-voice and "
    "settings-closed-messages; ends on 'rig: VERDICT mod-settings-closed'. closedguest (host and guest of one session, in a "
    "world): the host turns the skin changes rule off and on, and the guest's open page must close his Skin changes row with the "
    "guest's sentence and open it again with his own value; ends on the guest's 'rig: VERDICT mod-settings-closed' PASS, or "
    "either peer's FAIL or INVALID.")
CFG_ENUM(mod_settings_drill_red, "mod_settings_drill_red", "dev", "off", "off|back|binds|escape|owned|menuline|thanks|server|headers|act_staged|meter_always|off_draws|red_forget_nothing|guest_rules_own_write|cheats_switch_wildcard|guest_rules_budget|chat_apply_off|chat_editor_check_off|page_stays|refused_silent|messages_rule_off", "VOTVCOOP_DEV_MOD_SETTINGS_DRILL_RED",
    "Developer red arm of mod_settings_drill (never set otherwise). back (with menu): a change is written to the config at "
    "once instead of staged, so Back leaves the changed value and the drill must FAIL at the Back event. binds (with "
    "binds): the game's own setBind runs on our rows instead of being refused, so the game's input mappings change and "
    "the drill must FAIL at the key event. escape (with binds or binds_pause): the hold's release on the game's Escape is "
    "off, so the drill must FAIL with 'the hold leaked past Escape' once the page has left the Binds screen or the pause "
    "menu has closed. owned (with binds): the Binds screen takes a key the mod already uses, so the drill must FAIL at the "
    "ping row's refusal. menuline (with menuline): the boot returns before the menu is installed, as it did while the row hid "
    "the line, so the drill must FAIL when Start game opens. thanks (with menuline): the roll stays shown under "
    "ui.hide_thanks, so the drill must FAIL at that step. "
    "server (with server): the state function is kept off for the whole run, so the client's first judgment finds "
    "the hosting rows shown and the drill must FAIL there. headers (with headers): two neighbouring rows of the expected "
    "order are swapped, so the drill must FAIL naming them. act_staged (with headers): the press of [Open folder] stages a "
    "value for the act, so the drill must FAIL at the press. meter_always (with headers): the microphone row is kept up in "
    "Push to talk, so the drill must FAIL at that row. off_draws (with nameplates): the preview draws a plate under "
    "the style Off, so the drill must FAIL at the Off step. red_forget_nothing (with headers): the Forget dialog's Forget "
    "clears nothing, so the drill must FAIL at that step. guest_rules_own_write (with guestrules): the guest's Apply writes "
    "through the row's own writer with its door open, so his own file changes and the drill must FAIL right after Apply. "
    "cheats_switch_wildcard (with guestrules): a wildcard opens the cheats switch too, so the drill must FAIL at "
    "`multivoid.*`. guest_rules_budget (with guestrules): every line takes from one budget, so the host drops some of the "
    "guest's Apply and the drill must FAIL on its line. page_stays (with page): a press of the page button changes nothing, "
    "so the drill must FAIL at the first press of it. refused_silent (with refused): Apply leaves the foot alone, so the drill "
    "must FAIL with 'the foot does not name the refused row'. "
    "chat_apply_off (with chat): Apply writes no chat choice, so the "
    "drill must FAIL right after Apply. chat_editor_check_off (with chateditor): Done works on a table the check "
    "refuses, so the drill must FAIL at the two alike names. messages_rule_off (with closed): the Messages rows stay open "
    "whatever the host's rule says, so the drill must FAIL at the first rule it turns off.")
CFG_FLAG(drill_drop_first_press, "drill_drop_first_press", "dev", false, "VOTVCOOP_DRILL_DROP_FIRST_PRESS",
    "Developer red arm of the posted-click press check (never set otherwise): the first button-down a drill posts in the run "
    "is not posted, as a press Slate never took. A drill that waits for its button to read pressed (the mod-settings drills) "
    "logs 'posted_click: press 1 did not register', aims again and still reaches its verdict; with drill_press_open_loop on "
    "too it must end INVALID.")
CFG_FLAG(drill_press_open_loop, "drill_press_open_loop", "dev", false, "VOTVCOOP_DRILL_PRESS_OPEN_LOOP",
    "Developer red arm of the posted-click press check (never set otherwise): the button-up is posted a tick after the "
    "button-down without waiting for the button to read pressed, as the drills did before the check. With "
    "drill_drop_first_press the lost press is then not seen and the drill must end INVALID.")
CFG_ENUM(drill_disturb_click, "drill_disturb_click", "dev", "off", "off|capture|leave|move|deactivate", "VOTVCOOP_DRILL_DISTURB_CLICK",
    "Probe of a drill's posted clicks (never set otherwise): between the button-down and the button-up of the run's first "
    "click that a button was read to take, the game window lets go of the mouse (capture), or gets the message of a cursor "
    "that left it (leave), of a hand's mouse move (move), or of an application no longer in front (deactivate). A drill that "
    "still passes shows that this loses no click, as at the main menu for all four; a lost one gets the drill's own verdict "
    "and a click_trace line.")
CFG_ENUM(build_probe, "build_probe", "dev", "off", "off|on", "VOTVCOOP_BUILD_PROBE",
    "Probe (BOTH peers, the same value, the peers' folder VOTVCOOP_CAN_DIR absolute): the nail, the wall and the poster "
    "measured where the Blueprint dumps stop. The host, walked by the director to the level's wall, throws a brick, "
    "swings an axe and detonates an explosion at it, and logs the damage routes that fired with their callers and the "
    "wall's health; then both peers spawn an unfinished wall at one place and the client throws a brick into its own, "
    "each logging whether the overlap delegate fired on its copy. Observe only: it cancels nothing. Lines tagged "
    "build-probe; ends on build-probe: DONE.")
CFG_FLAG(build_state_probe, "build_state_probe", "dev", false, "VOTVCOOP_BUILD_STATE_PROBE",
    "Probe (BOTH peers, the peers' folder VOTVCOOP_CAN_DIR absolute; a fresh host): how a nail, a wall and a poster are "
    "born, changed and found. Once the join is over the host puts in nails by the projectile and the held verbs, breaks "
    "them three ways, applies a record to a live nail, makes an unfinished and a finished wall the wallbuilder's way, reads "
    "the level's wall and poster, and applies a record to a damaged wall; the client asks the game's key registry for a "
    "mirrored prop and a save-loaded one. Observe only: it cancels nothing. Lines tagged build-probe, ordered by a "
    "sequence number; ends on build-probe: DONE.")
CFG_ENUM(build_identity_drill, "build_identity_drill", "dev", "off", "off|green|key_read_off|settle_count_off",
    "VOTVCOOP_BUILD_IDENTITY_DRILL",
    "Drill (BOTH peers, the same value, the peers' folder VOTVCOOP_CAN_DIR absolute; run with --rejoin and "
    "--rejoin-env VOTVCOOP_BUILD_IDENTITY_REJOIN=1 on a New Game): the nail, wall and poster pieces carry keys the prop "
    "lane reads. At each peer's world-ready edge every live piece reads a key (i1); the level wall's and the five "
    "posters' keys are the same on both peers (i2) and on the rejoined client (i3); the client's load episode ends "
    "with no piece unsettled (i4). green: judge it. key_read_off: a piece reads keyless again, i1 FAILs. "
    "settle_count_off: the settle count ignores the key read, i4 FAILs. Lines tagged build-identity; the host ends on "
    "rig: VERDICT build-identity PASS.")
CFG_ENUM(building_join_drill, "building_join_drill", "dev", "off", "off|green|enrol_off|adopt_off|gone_off|nail_drop_off",
    "VOTVCOOP_BUILDING_JOIN_DRILL",
    "Drill (BOTH peers, the same value, the peers' folder VOTVCOOP_CAN_DIR absolute; run on a fresh host world with "
    "--rejoin and --rejoin-env VOTVCOOP_BUILDING_JOIN_REJOIN=1): the host's existing walls and posters are bound on a "
    "joiner, and a piece the host loses after the joiner's world is cut is deleted by name. At the end op of the host's "
    "piece replay the first join's level wall and five posters are each bound to a host row (j1); in the rejoin the host "
    "destroys one poster and one nail (put between two props before the cut) right after the capture, which the rejoined "
    "client must no longer hold (j2, j2b), and its destroy of the nail must spawn no nailDrop (j2b), the wall and the "
    "four other posters standing and bound (j3). green: judge it. enrol_off: the host makes no rows, j1 FAILs. adopt_off: "
    "the joiner binds nothing, j1 FAILs. gone_off: the host names nothing gone, j2 FAILs. nail_drop_off: the joiner "
    "destroys the nail without suppressing its drop, j2b FAILs. Lines tagged building-join; the "
    "host ends on rig: VERDICT building-join PASS.")
CFG_FLAG(host_alone_wipe, "host_alone_wipe", "dev", false, "VOTVCOOP_HOST_ALONE_WIPE",
    "Red switch (the HOST): when its last client leaves, the session lives on, but the teardown that runs is the "
    "session end's: everything a lane keeps for a host that is alone is dropped, as before the host-keeps rows. "
    "Every host-keeps drill's red arm sets it; it changes only which teardown runs, so it is armed per run.")
CFG_ENUM(join_walk_red, "join_walk_red", "dev", "off", "off|nowisp", "VOTVCOOP_JOIN_WALK_RED",
    "Red switch (the HOST) for the walk that enrols the creatures already in the world when a joiner's join is served. "
    "nowisp: an untracked plain wisp is left out of it, so a wisp the lane did not record at its spawn never reaches the "
    "joiner. The red of host_keep_drill=things, which then FAILs for the wisp.")
CFG_ENUM(wa_keep_drill, "wa_keep_drill", "dev", "off", "off|green", "VOTVCOOP_WA_KEEP_DRILL",
    "Drill (BOTH peers, the same value; run on a New Game with VOTVCOOP_CAN_DIR (one absolute folder) on both, --rejoin, --rejoin-marker 'wa-keep: LIFE1 DONE' and "
    "--rejoin-env VOTVCOOP_WA_KEEP_DRILL_REJOIN=1): a host whose last client left keeps its tracked world actors, so "
    "a client that rejoins alone is sent them. Once the first client's join is over the host runs the jellyfish path's spawn; the "
    "client says LIFE1 DONE when a fish mirror is materialized and the rig kills it. The rejoiner is the "
    "host's lone client: at the host's connect snapshot for it a live jellyfish must have been sent (else FAIL), "
    "and the rejoiner says PASS when its mirror is materialized. green: judge it. The red is host_alone_wipe=1 on the "
    "host (--host-config): the snapshot sends none and the host "
    "FAILs. Lines tagged wa-keep; the verdict is rig: VERDICT wa-keep.")
CFG_ENUM(host_keep_drill, "host_keep_drill", "dev", "off", "off|fixture|event_elapsed|event_alone|atv_seat|things",
    "VOTVCOOP_HOST_KEEP_DRILL",
    "Drill (BOTH peers, the same value; run on a New Game with VOTVCOOP_CAN_DIR (one absolute folder) on both, --rejoin, "
    "--rejoin-marker 'host-keep: LIFE1 DONE' and --rejoin-env VOTVCOOP_HOST_KEEP_DRILL_REJOIN=1): a host whose last client "
    "left keeps what it owns, so a client that rejoins alone is told it as before. fixture: once the first client's join "
    "is over the host makes two warp arrows and ends the first; the client says LIFE1 DONE when its copy of the second "
    "stands and the rig kills it. At the host's connect snapshot for the rejoiner the second arrow must be sent under "
    "the number it had (else FAIL), and the rejoiner says PASS when its copy has it. event_elapsed: the host fires the game's "
    "alien sounds and life 1 says LIFE1 DONE when it has begun; at the host's join snapshot for the rejoiner the event "
    "must carry its begin time (else FAIL), and the rejoiner says PASS when its snapshot carries an elapsed of a second or "
    "more. event_alone: the same, but the host fires the sounds after the client left (LIFE1 DONE is the host's word that "
    "the join is over). atv_seat: once the first client's join is over the host puts an ATV beside itself, writes its "
    "driver's row for a slot nobody holds and takes a passenger seat by the rider's own request; life 1 says LIFE1 DONE "
    "when its copy holds that row. Once the host is alone its rider record, the ATV's row and its own sit must stand (else "
    "FAIL), and the rejoiner says PASS when its copy holds the row. The red of these four is host_alone_wipe=1 on the host "
    "(--host-config): the number is given again, the begin time is lost or the host is stood up, and the host FAILs; "
    "event_alone's is event_begin_needs_peer=1 on the host. things: once the join is over "
    "the host sets its clock to night and makes beside itself two pairs of cups joined by two anchored hooks, a fifth cup, "
    "a pinecone, a dingus marked found, the night eyes far behind it, a wisp 160 m off (staged once it has landed) and a "
    "whiteboard it puts a pen down on, so that it holds the board's claim, "
    "and leaves them in its world; when the client shows them LIFE1 DONE is said and the rig kills it. Alone, the host "
    "makes a second pair of eyes; while the rejoiner loads, it takes its second hook down. The rejoiner says which of the "
    "seven things it shows (a rejoiner under 100 m from the wisp cannot judge it), then the host destroys its first hook and "
    "ends its pinecone by lifespan and the rejoiner says whether its copies of those and of the second hook are gone; the "
    "fifth cup's destroy, sent last, marks that the words are behind. PASS when all seven are shown and all three are gone, "
    "else FAIL naming every one in one line; a thing not staged or not measured is INVALID and named. Lines tagged "
    "host-keep; the verdict is rig: VERDICT host-keep.")
CFG_FLAG(event_begin_needs_peer, "event_begin_needs_peer", "dev", false, "VOTVCOOP_EVENT_BEGIN_NEEDS_PEER",
    "Red switch (the HOST): the watch on the game's event registry records no begin or end while the host has no peer, as "
    "it once did, so an event that begins while the host is alone has no begin time at the next join. The host_keep_drill "
    "arm event_alone's red; it changes only that early return, so it is armed per run.")
CFG_ENUM(building_state_drill, "building_state_drill", "dev", "off",
    "off|green|poster|poster_case_off|rug|rug_birth_off|rug_inert_off|rug_replay_off|rug_alone|birth_off|xform_off|record_off|crack_off|inert_off|destroy_off|swap_destroy_off|replay_state_off|dupe_on_rejoin|client_build_off|build_hint_off|"
    "wall_hit|wall_hit_end|wall_hit_far|wall_hit_air|hit_off|"
    "nail|nail_birth_off|nail_unconstrain_off|nail_attach_off|nail_state_off|nail_inert_off|nail_dcancel_off|nail_destroy_off|"
    "nail_pin_break|nail_hold_off|nail_replay_state_off|nail_hit|nail_hit_wall|nail_hit_off|nail_hit_single|nail_hit_far|nail_hit_air|"
    "nail_guard|nail_guard_host|nail_guard_off|nail_guard_swing_off|nail_guard_hold_off",
    "VOTVCOOP_BUILDING_STATE_DRILL",
    "Drill (the host and BOTH clients, the same value, the peers' folder VOTVCOOP_CAN_DIR absolute; run on a fresh host "
    "world with mp.py smoke --clients 2, the second client rejoining): the host's walls and posters are born, changed and "
    "removed on every client, and a client cannot change one. Each host act is followed by a mark the first client judges "
    "at: a wall and an unfinished wall built as the wallbuilder builds them (h1), a damage (h2), a poster (h3), a client's "
    "own damage call that must change nothing (h4), the wall destroyed (h5), a wall built from an unfinished wall the "
    "clients hold (h7); then the second client rejoins and, inside its join window, the host builds a wall and damages it, "
    "and every piece standing is counted once (h6). green: judge it. birth_off: the host sends no birth, h1 FAILs. "
    "xform_off: the client spawns at the origin, h1 FAILs. record_off: the host sends no state, h2 FAILs. crack_off: the "
    "client writes no crack, h2 FAILs. inert_off: a client's damage runs, h4 FAILs. destroy_off: the host sends no destroy, "
    "h5 FAILs. swap_destroy_off: the host sends no destroy for the replaced unfinished wall, h7 FAILs. replay_state_off: "
    "the join replay sends no state, h6 FAILs. dupe_on_rejoin: the rejoined client binds no piece of the replay, so a "
    "state spawns a second copy, h6 FAILs. After h7 the first client calls a cheat wallfixer loop by reflection (h8), which must cancel and ask for the hint. client_build_off: that row runs, h8 FAILs. build_hint_off: no hint is asked for, h8 FAILs on the requests. poster: ONE client and the host's poster alone, of the class the level's posters have (the engine reads it back as poster_c): it must reach the client; INVALID when the level holds no poster_C or the engine spells it poster_C (the arm cannot tell). poster_case_off: the family check compares names letter for letter, as it once did, so the host does not write the poster's birth and h3 FAILs. "
    "rug (the host and ONE client, which rejoins; new_game_rules=customContent=1): the rugs the host lays from rolls, paints and takes up are the client's and the rejoined client's, and each of the client's own lays from the hand and on the ground and its picker is cancelled there with nothing asked of the host (r1..r5). rug_birth_off: the host sends no birth, r1 FAILs. rug_inert_off: the client's rug and roll calls run, r3 FAILs. rug_replay_off: the join sends no state for a rug, r5 FAILs. rug_alone: the host and no guest lays, takes up, saves, reloads and finds its rugs as they were. "
    "The hit arms run in place of the wall's steps, "
    "with ONE client: the host builds a long wall (scale X 6; X 10 in wall_hit_end) and the client walks to 80 cm in front of it, "
    "takes a crowbar and swings through the player's own attack until the host serves the hit; the host's health must fall and the "
    "client's copy must say the host's health and crack at the host's mark. wall_hit: the swing is at the wall's middle. "
    "wall_hit_end: 40 cm in from the far end of the longer wall, further than 300 cm from the wall's origin, where the old rule "
    "of the origin would have refused it. wall_hit_far: the client claims a point beyond the crowbar's reach and the host must refuse "
    "it (out of reach). wall_hit_air: the client claims a point 50 cm in front of the wall and the host must refuse it (not on "
    "target). hit_off: the client's claim is not made, and the client FAILs at its first swing. "
    "The nail steps run in place of the wall's under nail (the green) and the nail_ "
    "reds, with VOTVCOOP_BODY_PUSH_OFF=1 on all three peers: the first client judges a pair nailed and linked to its two "
    "mirrors (n1), the host's carry (n2) and the client's carry (n3) with the pair following, the broken body (n4), the "
    "client's own addDamage and d2 (n5), an end destroyed (n6), a single nail carried and then paired (n7), a box pinned to "
    "the Landscape, which holds still and whose push claim and grab are refused (n8); the second client rejoins into 40 boxes and a pair nailed in its join window (n9). nail_birth_off: "
    "no birth for a nail, n1 FAILs. nail_unconstrain_off: the copy keeps its constraint, n1 FAILs. nail_attach_off: the copy "
    "is not attached as the host's, n1 FAILs. nail_state_off: no state for a nail, n4 FAILs. nail_inert_off: a client's "
    "nail bodies run, n5 FAILs. nail_dcancel_off: d1 and d2 run on a client, n6 FAILs. nail_destroy_off: no destroy for a "
    "nail, n6 FAILs. nail_pin_break: a nail pinned to the world is unconstrained too, n8 FAILs. nail_guard (ONE client): n8's box on the Landscape alone; the client's crowbar swing, its push claim and its grab must all be refused (the swing for the pin, the box standing), and then the host's own grab of the box must be kept. nail_guard_host: the same with the client's own check off, so the host must end the hold. nail_guard_off: no peer reads a nail but the election, so the swing is refused and the claim is granted (FAIL). nail_guard_swing_off: the election alone reads no nail, and the swing elects the client (FAIL). nail_guard_hold_off: the holds skip the nail, the host drives the box for the client (FAIL). nail_hold_off: the link "
    "does not wait for its ends, the boot selftest FAILs (no rig arm). nail_replay_state_off: the join replay sends no "
    "state, n9 FAILs. The nail hit arms measure what a client's swing at a nail strikes and what the host's judge says of it, with "
    "ONE client and VOTVCOOP_BODY_PUSH_OFF=1 on both peers: nail_hit nails a pair of boxes (n1's) and nail_hit_wall nails a box to the "
    "face of a wall the host builds (n8's); the client walks to a stand 80 cm out from the nail's head, checks that its own line "
    "meets the nail, takes a crowbar and swings. The struck actor of the first three swings is logged on the client ('swing N "
    "struck ... copy=1' when it is the nail); the host's first refusal that is no timing one ends the arm INVALID naming the "
    "reason; a served swing must end the nail, send its destroy, leave a drop that reaches the client, and leave the client's "
    "copy gone. nail_hit_single: a single nail on one box with nothing behind its tip (n7's; INVALID when the line 30 cm behind "
    "the tip meets anything). nail_hit_off: the client's claim is not made, and the client FAILs at its first swing ('a client's "
    "swing at a nail was not claimed'). nail_hit_far: the client claims a point beyond the crowbar's reach on the pair's nail and "
    "the host must refuse it (out of reach). nail_hit_air: the client claims a point 30 cm to the side of the pair's nail, across "
    "its axis, and the host must refuse it (not on target). "
    "Lines tagged building-state; the host ends on rig: VERDICT building-state PASS.")
CFG_FLAG(building_state_drill_force_block, "building_state_drill_force_block", "dev", false,
    "VOTVCOOP_BUILDING_STATE_DRILL_FORCE_BLOCK",
    "Modifier (the HOST) of building_state_drill=wall_hit, wall_hit_end, wall_hit_far and wall_hit_air, never set in play: the "
    "first placement of the long wall counts as blocked ('blocked (forced)' in the log), so the host destroys it and places the "
    "wall again. The host then waits for the client to say its copy of the replaced wall is gone ('wall_hit_replaced ok at the "
    "mark of step 14' on the client) before the second placement; the leg proves the destroy of a replaced wall reaches the "
    "client.")
CFG_ENUM(content_drill, "content_drill", "dev", "off", "off|measure|firstdraw|formats|board|claim|cross|claimjoin|handoff|cap|share|hostile_wb|paper_draw|paper_host|paper_join|paper_join_open|paper_forced|paper_stale|paper_new", "VOTVCOOP_CONTENT_DRILL",
    "Drill with the measure modes and the whiteboard's proof legs. The legs (every peer, the same value; the HOST says the "
    "verdict as rig: VERDICT content PASS|FAIL|INVALID, a bound says only INVALID): board (two clients: one draws, its "
    "capture and the host's and the other client's picture agree, and the observer's bytes are the host's re-encode), claim (a "
    "client's pen-down on the host's board is cancelled, the host's release follows its picture, the client's next pen-down is "
    "granted), cross (two clients press at once: one holds, the other is forced out, all pictures agree), claimjoin (a client "
    "joins while the host holds a board: the claim reaches it before the picture, its pen-down is cancelled), handoff (the "
    "revision gate: the next writer waits for the host's copy, the author is not held, a copy that fails opens the gate), cap (the "
    "host's wb_cap_sec ends a claim: the holder's picture applies and its re-claim is refused in the cooldown; with "
    "claims_ignore_end on the client the bound ends it), share (a join's Save with and without a board fan-out: the 20% rule), "
    "hostile_wb (content_hostile names the arm), and the drawable paper's legs: paper_draw (two clients: one draws and closes, the host and "
    "the other client equal), paper_host (the host draws, a client equal), paper_forced (the host ends the drawer's claim: its "
    "drawing still crosses), paper_join (a paper drawn before a joiner's cut and one after: the joiner equal on both), paper_join_open "
    "(a joiner arrives while the host's paper screen is open and gets the drawing at its close), paper_stale (two clients, "
    "content_hold_copy_ms on the clients: the second client's open of a paper whose copy is behind is refused by the revision gate, "
    "then its copy equals the first's), paper_new (two clients: one uses a pencil on a sheet, draws on the paper it made and closes; the "
    "host and the other client have that paper with the drawing, at a place of its own in the save; reds: content_new_paper_red). Reds: content_paper_kind_off (set on the HOST of paper_draw), content_rev_off (set on the "
    "clients of paper_stale: the open passes and the stale picture applies over the first's).The reds are the content_*_off rows; content_dense_boards makes the share leg's boards heavy. The measure modes: "
    "measure (the HOST alone, a fresh world; a client does nothing): the host spawns whiteboards and a pen around its "
    "camera, strokes some by the game's own path (initDraw, the camera swept over the board so the board's tick draws), "
    "replays the recorded segments on others through its own canvas, and prints one MEASURE <fact> = <value> line per finding: "
    "whether the script gate sees whiteboard_C::makeTris and a reflected call of it, whether a replay from the full float "
    "record, from the points alone and from points rounded to u16 gives the same pixels, whether a canvas opened and closed "
    "on another board inside a stroke harms it, what a render-target read mid-stroke holds, and what a segment costs. It "
    "judges nothing: it ends on rig: VERDICT measure DONE, or INVALID when a board's render target never exists. "
    "firstdraw (a joined CLIENT alone; a host does nothing): once the client's world is up, each pen material's first draw "
    "in the process (inst_wbPenDraw R, G, B, Bl and the eraser's mat_wbEraser) on a fresh board, read against a blank board, then "
    "its second draw on another; prints MEASURE fd.first_draw.<material> and fd.second_draw.<material> = inked <px> or lost, and "
    "ends on rig: VERDICT firstdraw DONE, or INVALID. content_prewarm adds a draw of each material onto a 16x16 target first. "
    "formats (the HOST alone): the measure drill's fresh-board arms and one game stroke, then MEASURE fmt.* lines: the board's "
    "render target as a PNG at quality 1 and 100 (sizes, byte-equality, chunk list, header), as a JPEG at quality 90 (size, "
    "segment list), the bay window's getCode bytes by their JPEG segments (fmt.jpeg.window = none found when no window is "
    "loaded), and initDraw(false) run twice on the stroked board (fmt.double_end). Ends on rig: VERDICT measure DONE, or INVALID.")
CFG_FLAG(content_prewarm, "content_prewarm", "dev", false, "VOTVCOOP_CONTENT_PREWARM",
    "Drill arm (content_drill=firstdraw, the client): before the first draws, one segment is drawn with each pen material onto "
    "a 16x16 render target made by CreateRenderTarget2D and never shown, to see whether a material's first draw on a board then "
    "inks. Off, the first draws are the process's first use of each material.")

CFG_FLAG(clump_probe, "clump_probe", "dev", false, "VOTVCOOP_CLUMP_PROBE",
    "Diagnostic probe (both roles; no behaviour change): a garbage clump's birth and launch. The host reads each clump at "
    "its FinishSpawningActor post (class, element id, place, root velocity) and one tick later (place, velocity, the root's "
    "class and whether it simulates), logs a census line each second while any is probed (births, alive, in flight, the "
    "oldest in flight, the probe's own cost) and each clump's end (converted to a pile, or destroyed). A client logs each "
    "PropSpawn'd clump it applies (root class, simulates, held by the load catch, place) and its displacement a second "
    "later. At most 512 clumps are probed on the host.")

CFG_FLAG(flesh_rain_now, "flesh_rain_now", "dev", false, "VOTVCOOP_FLESH_RAIN_NOW",
    "Dev knob (HOST; the burst clump_probe measures): ten seconds after the first joined peer's world is ready, spawns "
    "event_fleshRain_C as the game's own day-night roll does (at the origin, no field written), which then drops 400 "
    "garbage clumps about the camera, one per 0.2 s after a 5 s intro. Says `clump_probe: flesh rain spawned at <x y z>` "
    "and, 90 s later, `clump_probe: DONE`, the end of the measure and no verdict.")

CFG_ENUM(clump_drill, "clump_drill", "dev", "off", "off|rain_roll|mid_join", "VOTVCOOP_CLUMP_DRILL",
    "Drill (BOTH peers; run with flesh_rain_now on the host): a garbage clump the game births of no pile has its id in its "
    "birth frame and rolls on every peer. The client says rig: VERDICT clump_<arm> PASS, FAIL or INVALID, a FAIL where it is "
    "decided. rain_roll: a rain clump (chip type 5) whose host move to its ToPile is at least 250 cm is frozen when its "
    "mirror got no roll pose before it; a flesh pile that arrives by a PropSpawn is the census route; PASS at the rain's end "
    "with 20 judged, and fails when the host's median from a clump's birth to its express is over 250 ms (the "
    "census route, not the birth frame). mid_join: the same judgement of the clumps a joiner's snapshot materialises, PASS at 5 "
    "judged; the client says `clump_drill: rain judged-ready` for the rig's rejoin marker.")
CFG_FLAG(clump_birth_off, "clump_birth_off", "dev", false, "VOTVCOOP_CLUMP_BIRTH_OFF",
    "Developer red arm (HOST) of clump_drill=rain_roll, never set: the clump family takes no birth, so a rain clump comes by "
    "the census, late, and the drill must say FAIL.")
CFG_FLAG(clump_snapshot_gen_off, "clump_snapshot_gen_off", "dev", false, "VOTVCOOP_CLUMP_SNAPSHOT_GEN_OFF",
    "Developer red arm (HOST) of clump_drill=mid_join, never set: a join snapshot row of a clump leaves out the clump's "
    "generation, so the joiner holds every roll pose of it, and the drill must say FAIL.")
CFG_INT(probe_add_component, "probe_add_component", "dev", 0, 0, 3, "VOTVCOOP_PROBE_ADD_COMPONENT",
    "Probe (the HOST): does the native-function seam see a gun's AddComponent? 1 -- a post hook on Actor.AddComponent logs one "
    "`add_component_probe:` line per distinct caller function and result class, the pre hook is tried once and its install "
    "verdict logged, and once the host's world has settled the host holds the zero-g gun and the disintegrator in turn, aimed "
    "at a fresh box, and presses each one's own left use. `rig: VERDICT addcomp-probe` PASS when the hook fired from a frame of "
    "each gun's own class, FAIL when a gun's component stands on the box and the hook never fired, INVALID on a bound or when "
    "the function is not native. 2 -- the same presses with the shot mechanism's pre hook armed while a gun's own left use runs (red: shots_effect_refuse_off): it refuses an "
    "add made from a frame of that gun's class whose template class is the gun's component (the zero-g gun's comp_zerog_C, the "
    "disintegrator's comp_disintegrate_C) and runs every other add. `rig: VERDICT addcomp-refuse` PASS when both guns were "
    "pressed, neither component stands on its box, and the box's own add was still seen by the post hook as the box was made; "
    "FAIL when a component stands or that control add was not seen; INVALID on a bound or an aim failure. 3 (every peer, the same value) -- two measures, no hook: the host adds each gun's component to a box through the gun class's default object as the template context (`rig: VERDICT addcomp-measure-host` PASS when both are born), and once a third box's mirror binds on the client it logs the mirror's physics state and place, adds comp_zerog_C to it and logs again (`rig: VERDICT addcomp-measure-client` PASS when measured). It MUTATES the "
    "world (a box, the host's hand).")

CFG_FLAG(bury_probe, "bury_probe", "dev", false, "VOTVCOOP_BURY_PROBE",
    "Diagnostic probe (BOTH peers; the host ends the run): at world-ready, each undergroundGarbageSpawner_C with its "
    "aroundPlayer, duration, spawnRadius and skipLandscape, and the class held by the first five susDirtHole_C's child "
    "hole; every 60 s the gamemode's allDirtholeItems (held, new, gone, classes); on the host every 30 s whether "
    "SphereOverlapActors (radius 50, Pawn, class mainPlayer_C) at each puppet finds it. Reads only, nothing on the wire. "
    "Lines tagged bury-probe; the host says 'rig: VERDICT bury-probe DONE' once the spawner, the susDirtHole, two mounds "
    "and two overlap lines are said, or 'rig: VERDICT bury-probe INVALID -- <what is missing>' 300 s after its world-ready.")
CFG_FLAG(window_probe, "window_probe", "dev", false, "VOTVCOOP_WINDOW_PROBE",
    "Diagnostic probe (BOTH peers; each says DONE): 'window_probe:' lines. MEASURE 1 at world-ready counts the d_window_C "
    "actors with their keys. MEASURE 2 (the host, 10 s on) draws two overlapping 75 px dabs both ways on a scratch copy of "
    "rt_w and hashes the pixels. MEASURE 3 (60 s from world-ready, a pre hook on K2_DrawMaterial) logs every draw the window "
    "makes: brush, place, size, rotation, the drawing BP function and the brush's opac read from its parameter array; the host "
    "calls dirtify once at 20 s. MEASURE 4 says whether each brush is a sponge's dynmat and what this peer's prop code says "
    "of that sponge. Reads only; nothing on the wire except the host's one dirtify, which splotches its window. Ends "
    "'window_probe: DONE'.")
CFG_ENUM(window_drill, "window_drill", "dev", "off", "off|splotch|dab_held|client_cancel|gap|join", "VOTVCOOP_WINDOW_DRILL",
    "Drill, the bay window's draw stream, TWO peers (the host and one client, mp.py --clients 1), this row on BOTH. Every arm ends with the "
    "host's hash of the window's render target against the client's at the same stream position, said as rig: VERDICT window-drill "
    "PASS|FAIL|INVALID (a bound says only INVALID; a client that skipped an echo after a foreign draw says INVALID, since the order "
    "differs by one step of 255 where two dabs overlap). splotch -- the host's own dirtify draws three splotches (red window_stream_off: "
    "the host sends none, FAIL at the host). dab_held -- the client holds a sponge and, once the host has its body within reach, dabs the window three times through "
    "cleanAtPoint: its own dab stays, the host draws and numbers it, the echo is skipped. client_cancel -- the client's own dirtify is "
    "refused and its target is unchanged. gap -- with window_drop_one on the host, one draw is left out of the client's copy; the client "
    "asks for the picture and converges (red window_gap_want_off: FAIL at the client). join -- the host draws four splotches one tick "
    "apart once its picture of the window is handed to the joiner, while the picture is on the way, and the joiner's window must equal "
    "the host's (no block over the margin; INVALID unless draws reached the client before its picture landed: set "
    "content_hold_copy_ms on the client; red window_join_hold_off: FAIL).")
CFG_FLAG(window_stream_off, "window_stream_off", "dev", false, "VOTVCOOP_WINDOW_STREAM_OFF",
    "Developer red arm of the bay window's drill: never set; the host. The host's numbered draws of its window are not sent (a "
    "window_draw_stream that sends no WindowDraw), so a client's window differs from the host's after the host's next splotch.")
CFG_FLAG(window_drop_one, "window_drop_one", "dev", false, "VOTVCOOP_WINDOW_DROP_ONE",
    "Developer knob of the bay window's drill (the gap arm): never set; the host. The first numbered draw sent after a client is "
    "world-ready is left out of that client's copy alone, so its next draw shows a gap in the seq.")
CFG_FLAG(window_gap_want_off, "window_gap_want_off", "dev", false, "VOTVCOOP_WINDOW_GAP_WANT_OFF",
    "Developer red arm of the bay window's drill (the gap arm): never set; the client. A client that sees a gap in the window's stream "
    "sends no WindowWant, so its picture is never repaired and the drill says FAIL at once.")
CFG_FLAG(window_join_hold_off, "window_join_hold_off", "dev", false, "VOTVCOOP_WINDOW_JOIN_HOLD_OFF",
    "Developer red arm of the bay window's drill (the join arm): never set; the client. A client awaiting the window's picture draws the "
    "stream's draws as they arrive instead of parking them, and the older picture then overwrites them: FAIL at the host's compare.")
CFG_ENUM(bury_drill, "bury_drill", "dev", "off", "off|mound_cross|sweep|join|pulled|dig_reveal|bury|throw_measure|shovel_fill|pile_fill|swing_pile", "VOTVCOOP_BURY_DRILL",
    "Drill, the host's mounds (coop/world/bury), TWO peers (the host and one client, mp.py --clients 1), VOTVCOOP_CAN_DIR on both, "
    "this row on BOTH. mound_cross -- after both peers are world-ready the host takes its next mound birth; the client reports its "
    "copy's class, place bits and name hash and the HOST says 'rig: VERDICT bury-drill PASS|FAIL' at that report (red "
    "bury_row_place_off). sweep -- at its place-index build (the announce) the client stages one extra dirthole_item_C where the host has none; "
    "once the host's drain-done sweep is done it must be gone and the lane's sweep queue must have held it at the drain-done, and "
    "the CLIENT says the verdict there (a staging that moved is INVALID; red bury_sweep_off). join -- at its place-index build the "
    "client moves one save-loaded mound 1 cm; the "
    "joiner's bound plus spawned mounds must equal the host's snapshot at the drain's start: the client reports their count and a "
    "hash of (class, place bits) of the rows, the rows bound, the near binds, its world's mounds and the displaced mound's place hash, all at its "
    "drain-done, and the host says the verdict at that report; the near check is skipped, said, when the host ended the displaced "
    "mound's twin, and INVALID when the host could not read it (reds bury_drain_drop_row, bury_near_bind_off, bury_zero_bind). pulled -- the "
    "host buries a prop with the game's own path; once the client holds the mound and has hidden its prop copy, the host spawns a "
    "dirthole_C on the mound; at its mound's end the CLIENT says whether its prop copy is shown with its collision on (red "
    "bury_pulled_off). dig_reveal -- the CLIENT walks to a mound of the host's with its director, takes a shovel and swings at it; the "
    "dig is asked of the host, and the client says PASS when the host's hole is told, the mound has ended and the host's loot prop is "
    "bound here (red bury_client_choke_off). The join arm also judges the holes: the host digs one itself before the client joins, and at "
    "its hole drain-done the client reports its holes' count and digest to the host (red bury_hole_drain_off). bury -- the host "
    "digs a hole once the client is world-ready; the client walks to its copy with its director, takes a brick into "
    "its hand and uses it on the hole, which the host runs for it, and continues as pulled does, from the client's hidden prop copy to the mound's end "
    "(red bury_pulled_off). throw_measure -- NO VERDICT: the client digs on a mound, and that dig swing throws the dirt it loads, so the host spawns the ball its shovel threw; the client logs the notify order, NewVel, the answer, the ball's birth and how it ended (the engine's end of play, the dirthole that ended with it, the chip pile new beside it) and the holes born after the swing, ending on the line 'throw_measure: measured:' or INVALID (at once when the swing's dig took no ground or the host refused the throw). shovel_fill -- the host digs a hole beside the client's mound; the client takes a shovel, walks to the landing's distance from the hole's centre on the side away from the mound (the landing: the swing's measured birth offset and velocity, which throw to the left, falling to the hole's height), faces the yaw whose landing falls on the centre from where it stands, aims its dig at ground 40 to 70 cm ahead and swings, and the dirt the swing throws must end the hole: PASS at its end on both peers, INVALID at once when the swing's dig took no ground or the host refused it, and at the host ball's end with the hole standing (the red bury_throw_ask_off: no ball, and a far Dig ask after the throw is refused after any grant, where the client says FAIL). pile_fill -- the host spawns a chipType 9 pile by the client's stand beside a hole; the client takes it with the game's grab and throws it at the hole with the game's fire press; PASS at the hole's end (red bury_trash_throw_refuse). swing_pile -- the throw_measure staging (the client digs on a mound of the host's and its swing throws), judged on the swing's own chip pile and its cause: the CLIENT says 'rig: VERDICT bury-drill PASS' when a PropConvert lands a chip pile within 100 cm of the host ball's last place and the host's ball took its id at its birth (clump_birth), FAIL at the host's end mark when the ball's id came by another route (the census, or none: the steady re-seed can name a ball in flight, and its pile then converts all the same) or when the pile arrives as a PropSpawn, INVALID at once when the dig took no ground, the host refused the throw or its ball made no pile (red clump_birth_off on the host). It MUTATES the world.")
CFG_FLAG(bury_row_place_off, "bury_row_place_off", "dev", false, "VOTVCOOP_BURY_ROW_PLACE_OFF",
    "Developer red arm of the bury drill's mound_cross arm: never set; the client. A mound copy the lane spawns for a row stands "
    "50 cm off the row's place, so the host's compare of the report must say 'rig: VERDICT bury-drill FAIL'.")
CFG_FLAG(bury_sweep_off, "bury_sweep_off", "dev", false, "VOTVCOOP_BURY_SWEEP_OFF",
    "Developer red arm of the bury drill's sweep arm: never set; the client. The drain-done destroys no unbound local mound, so the "
    "staged mound stands and the client must say 'rig: VERDICT bury-drill FAIL' at the drain-done.")
CFG_FLAG(bury_drain_drop_row, "bury_drain_drop_row", "dev", false, "VOTVCOOP_BURY_DRAIN_DROP_ROW",
    "Developer red arm of the bury drill's join arm: never set; the host. The first row of a slot's drain is not sent, so the "
    "joiner holds one mound fewer than the snapshot and the host must say 'rig: VERDICT bury-drill FAIL' at the client's report.")
CFG_FLAG(bury_pulled_off, "bury_pulled_off", "dev", false, "VOTVCOOP_BURY_PULLED_OFF",
    "Developer red arm of the bury drill's pulled arm: never set; the host. The pull-out of the host's mound is not sent (its "
    "end still is), so the client's prop copy stays hidden and the client must say 'rig: VERDICT bury-drill FAIL' at the mound's end.")
CFG_FLAG(bury_near_bind_off, "bury_near_bind_off", "dev", false, "VOTVCOOP_BURY_NEAR_BIND_OFF",
    "Developer red arm of the bury drill's join arm: never set; the client. The near pass binds no copy, so the mound the drill "
    "moved 1 cm before the announce is swept and re-made instead of bound, and the host must say 'rig: VERDICT bury-drill FAIL' at "
    "the client's report (no row was bound by the near pass).")
CFG_FLAG(bury_zero_bind, "bury_zero_bind", "dev", false, "VOTVCOOP_BURY_ZERO_BIND",
    "Developer red arm of the bury drill's join arm: never set; the client. No row binds a save-loaded copy (neither pass), so "
    "every row spawns, and the host must say 'rig: VERDICT bury-drill FAIL' at the client's report (it held mounds and bound none).")
CFG_FLAG(bury_force_wait, "bury_force_wait", "dev", false, "VOTVCOOP_BURY_FORCE_WAIT",
    "Developer forcing row of the bury drill's join arm: never set; the host. The join arm then also buries a prop in a grab mound "
    "before the client joins, and that grab row waits for its prop (as if the prop had no element id) until the prop lane's "
    "snapshot for the slot ends; the drain-done is held meanwhile, the row is sent at that event and the arm must still PASS "
    "(a grab mound the drain-done swept FAILs it). The host logs 'bury: bury_force_wait holds the grab row'.")
CFG_FLAG(bury_client_choke_off, "bury_client_choke_off", "dev", false, "VOTVCOOP_BURY_CLIENT_CHOKE_OFF",
    "Developer red arm of the bury drill's dig_reveal arm: never set; the client. The hole gate lets a client's own hole run its reveal "
    "(it makes loot here the host never sent, and asks nothing), so the client must say 'rig: VERDICT bury-drill FAIL' at that hole's "
    "BeginPlay.")
CFG_FLAG(bury_judge_off, "bury_judge_off", "dev", false, "VOTVCOOP_BURY_JUDGE_OFF",
    "Developer red arm of the hostile drill's bury_dig and bury_use arms: never set; the host. The judge of a client's dig grants every ask, so the "
    "host makes a hole for the first ask, which the client's arm says FAIL at '[HOSTILE-DRILL] bury_dig FAIL'; the judge of a client's use "
    "runs the hole's verb for every use that names a living hole, which bury_use says FAIL at '[HOSTILE-DRILL] bury_use FAIL'.")
CFG_FLAG(bury_hole_drain_off, "bury_hole_drain_off", "dev", false, "VOTVCOOP_BURY_HOLE_DRAIN_OFF",
    "Developer red arm of the bury drill's join arm: never set; the host. The first row of a slot's hole drain is not sent, so the "
    "joiner holds one hole fewer than the drain owed and the host must say 'rig: VERDICT bury-drill FAIL' at the client's report.")
CFG_FLAG(bury_throw_ask_off, "bury_throw_ask_off", "dev", false, "VOTVCOOP_BURY_THROW_ASK_OFF",
    "Developer red arm of the bury drill's shovel_fill arm: never set; the client. A throw of the dirt on the client's shovel is still "
    "cancelled and its shovel is still emptied by the game's own caller, but the host is asked for nothing, so no dirtball is born on "
    "the host. The arm says 'rig: VERDICT bury-drill FAIL' at the answer to its far Dig ask, which the host refuses after any throw "
    "grant, with no born mark and the hole standing. The throw_measure arm says INVALID under it.")
CFG_FLAG(bury_trash_throw_refuse, "bury_trash_throw_refuse", "dev", false, "VOTVCOOP_BURY_TRASH_THROW_REFUSE",
    "Developer red arm of the bury drill's pile_fill arm: never set; the host. The host denies every client's throw of a carried trash "
    "clump as it denies one from a sender that does not hold the clump (the clump stays in the hold), so the hole stands and the "
    "client says 'rig: VERDICT bury-drill FAIL' at the host's mark of the refused throw.")
CFG_FLAG(mirror_sim_census, "mirror_sim_census", "dev", false, "VOTVCOOP_MIRROR_SIM_CENSUS",
    "Diagnostic census (both roles): the client counts the prop copies that do not simulate, at its settled world "
    "and 60 s later, and names by class those with no reason to: not static, frozen or asleep by its own flag, not "
    "parked, not under a drive, not attached. The host, before any peer is connected, stands a backpack and night "
    "glasses by the KPP gate and tells a world-ready guest their keys. Ends with 'mirror_sim: DONE PASS|FAIL|INVALID'.")
CFG_FLAG(opening_drill, "opening_drill", "dev", false, "VOTVCOOP_OPENING_DRILL",
    "Drill (the host and one client, both set): a guest's opening of a loose order box and a burger is the host's. The "
    "host opens one box itself, then the client taps the use key on boxes and burgers the host lays; each check is an "
    "[OPENING] line. While set, no burgerFinder achievement is given on either machine. Ends on 'rig: VERDICT opening "
    "PASS|FAIL|INVALID'. Reds: opening_red.")
CFG_ENUM(opening_red, "opening_red", "dev", "off", "off|ask|alt|twice|count|award", "VOTVCOOP_OPENING_RED",
    "Developer red arms of the opening drill (a guest opens an order box and a burger): never set. ask: a guest's "
    "opening is not asked of the host and runs on its own copy. alt: a press on a box without Alt is asked too. twice: "
    "a second press while an ask is on its way sends another. count: the host does not count the burger advancement. "
    "award: the guest drops the host's word that the burger completed it.")
CFG_ENUM(roll_act_red, "roll_act_red", "dev", "off",
    "off|ask_off|surface_off|yaw_host|reach_actor|own_drop_off|mark_kept|swallow_off|wait_off|type_off", "VOTVCOOP_ROLL_ACT_RED",
    "Developer red arms of a guest's lay and take-up of rugs and posters: never set. ask_off: a guest's own calls run on "
    "its copy, unasked. surface_off: the host lays at a place with nothing near it. yaw_host: a lay on the floor turns as "
    "the host looks. reach_actor: a lay at a place is judged by the reach to the roll. own_drop_off: the host lays a roll "
    "this guest did not just drop. mark_kept: a decided lay does not use up the drop. swallow_off: a press while a lay is "
    "under way drops the next roll too. wait_off: the host does not wait for the roll's record. type_off: the host lays a "
    "piece of its class's own type.")
CFG_ENUM(roll_act_hold, "roll_act_hold", "dev", "off", "off|drop|ask", "VOTVCOOP_ROLL_ACT_HOLD",
    "Developer holds of a guest's lay from the hand: never set. drop: the drop waits. ask: the lay is not asked of the "
    "host.")
CFG_FLAG(drop_record_withheld, "drop_record_withheld", "dev", false, "VOTVCOOP_DROP_RECORD_WITHHELD",
    "Developer red of the host's wait for a dropped item's save record: never set. A client's drop sends its intent and "
    "not the record behind it.")
CFG_ENUM(roll_drill, "roll_drill", "dev", "off", "off|green|forged|record|candle|poster", "VOTVCOOP_ROLL_DRILL",
    "Drill (BOTH peers, a host and one guest, VOTVCOOP_CAN_DIR absolute, a fresh host world with the custom content rule "
    "on): a guest's lay and take-up of rugs and posters. green: every way of laying and taking up, then a rejoin. forged: "
    "requests the guest sends past its own checks, each refused. record: a lay whose record never lands. candle: a candle "
    "laid, lit, met by a rejoin and taken up; reds roll_act_red=ask_off and candle_ask_off. poster: the level's own "
    "poster of a type of its own, taken up and hung again by the guest with that type on both peers; red type_off (host).")
CFG_STRING(roll_drill_legs, "roll_drill_legs", "dev", "", "VOTVCOOP_ROLL_DRILL_LEGS", false,
    "Drill, the host: the legs of the roll_drill arm to run, a comma list; empty runs all of them.")
