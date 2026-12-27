// coop/config/config_registry_rows_dev.inc -- the registry row list's [dev] section, the last one, included at
// the end of config_registry_rows.inc, so each row keeps its place in every expansion of the list: the handle
// declarations, the index enum, the row table and the handle definitions. The entry forms are that file's.

// The [dev] section. The master switch: absent or garbage defaults to on, the granular
// switches deciding; only an explicit off forces dev features off.
CFG_FLAG(enabled, "enabled", "dev", true, nullptr,
    "Master switch for ALL dev/test features below: an explicit 0 disables them; absent or "
    "1 lets the granular switches decide.")
CFG_FLAG(devkeys, "devkeys", "dev", false, nullptr,
    "Enable the developer hotkeys.")
CFG_STRING(save, "save", "dev", "s_may2026", "VOTVCOOP_SAVE", false,
    "Test framework: the save slot name loaded at auto-start.")
CFG_ROWFLAGS(save, kRowPersonText)
CFG_STRING(public_master_override, "public_master_override", "dev", "", "VOTVCOOP_DEV_PUBLIC_MASTER", false,
    "Test framework: the address the Public tab's master answers at instead of the production one "
    "(host:port, TLS; http:// for a cleartext fixture), so a lab run never contacts the production "
    "master. Empty means the production master. Read once at start, and only while the dev switch "
    "([dev] devkeys, with the master switch on) is on, so a player's ini without it never "
    "redirects the Public tab. An address the client cannot dial leaves the Public slot with none, so nothing "
    "is contacted and every contact fails where it is made.")
CFG_ROWFLAGS(public_master_override, kRowAddress)
CFG_FLAG(fresh_boot, "fresh_boot", "dev", false, "VOTVCOOP_FRESH",
    "Test framework: boot to a fresh new-game state instead of loading a save.")
CFG_FLAG(menu_autoload, "menu_autoload", "dev", false, "VOTVCOOP_MENU_AUTOLOAD",
    "Test framework: on a NATIVE menu launch, load the `save` slot from a worker once the play "
    "loop is already ticking -- the route a player takes, which no test scenario reached before, "
    "since the scenarios that load a world announce themselves as having booted into one. Says "
    "`rig: READY solo-world` when the world is up. Never on by default: it would load a save "
    "under a player who asked for the main menu.")
CFG_FLAG(static_2nd_player, "static_2nd_player", "dev", false, nullptr,
    "Spawn a static second-player puppet for camera/pose testing.")
// The version-port tooling's rows, their own file.
#include "coop/config/config_registry_rows_dev_port.inc"
CFG_FLAG(desk_diag, "desk_diag", "dev", false, "VOTVCOOP_DESK_DIAG",
    "Diagnostic (BOTH peers): periodically log the signal desk's state, and the digests a day "
    "rollover or a world load rolls per machine (the dish hash codes, the coordinate towers, the "
    "servers' upgrades), to diff host against client. The env twin arms both peers for one run.")
CFG_INT(desk_diag_ms, "desk_diag_ms", "dev", 1000, 100, 60000, nullptr,
    "Interval in milliseconds for the desk_diag log.")
CFG_INT(vitals_keepalive_sec, "vitals_keepalive_sec", "dev", 0, 0, 86400, nullptr,
    "Reset player vitals every N seconds (0 = off; long unattended test runs).")
CFG_FLAG(fill_needs, "fill_needs", "dev", false, "VOTVCOOP_FILL_NEEDS",
    "Test helper (BOTH peers; the vitals keepalive's food and sleep switch): once its world is up each peer writes its "
    "own food and sleep to 100, and again every 20 s, so a long drill's player does not faint at 0. Local, nothing "
    "crosses the wire. Leave off for a drill about food, sleep or fainting.")
// The drills of a session's join, rejoin and leave: their own file, one concept, included as
// _dev_port.inc and _dev_boundary.inc are.
#include "coop/config/config_registry_rows_dev_join.inc"
CFG_INT(bulk_queue_cap_ms, "bulk_queue_cap_ms", "dev", 2000, 0, 600000,
    "VOTVCOOP_DEV_BULK_QUEUE_CAP_MS",
    "How deep a queue a world-blob stream may stand behind, in milliseconds of the delivery "
    "measured on that link (0 = off, the byte rule alone). Bytes inside the transport's send "
    "buffer can be neither retracted nor reordered, so this is how long a cancelled transfer keeps "
    "spending the host's uplink. The 4 MiB buffer it replaces as the binding limit measured 5.6 s "
    "of queue on one policed joiner and 126 s on a slot losing a three-way race for one uplink, so "
    "2000 is 63x under the worst of that. 0 stages that before-picture on this same binary.")
CFG_FLAG(window_log, "window_log", "dev", false, "VOTVCOOP_WINDOW_LOG",
    "Diagnostic logging for window sync: each wipe sent, each value applied, and every window an index "
    "pass finds, one line each.")
CFG_FLAG(window_synth, "window_synth", "dev", false, "VOTVCOOP_WINDOW_SYNTH",
    "Test driver: once the joiner's world is ready, the host wipes a dirty window through its own "
    "cleanSponge in ten dabs each too small to send alone; their fall goes out when it passes the "
    "epsilon, and the client applies it.")
#include "coop/config/config_registry_rows_dev_weather.inc"
CFG_FLAG(meadow_selftest, "meadow_selftest", "dev", false, "VOTVCOOP_MEADOW_SELFTEST",
    "Autonomous selftest: the laptop signal database lane, every writer on the host and a client's row.")
CFG_FLAG(lid_drill, "lid_drill", "dev", false, "VOTVCOOP_LID_DRILL",
    "Autonomous drill: the portable PC's lid, opened on the host and closed on the client.")
CFG_FLAG(laptop_power_measure, "laptop_power_measure", "dev", false, "VOTVCOOP_LAPTOP_POWER_MEASURE",
    "Measure (BOTH peers, one client): the base computer's power chain. Each peer logs every followed entry of its "
    "graph; the host presses it on and off, reads the graph's idle call rate, and throws the light breaker in each "
    "delay of a boot. Lines tagged laptop-power-measure:; the host's verdict line carries the readings.")
CFG_FLAG(selftest_break_runtime_layer, "selftest_break_runtime_layer", "dev", false, "VOTVCOOP_SELFTEST_BREAK_RUNTIME_LAYER",
    "Red arm of the runtime-layer selftest: its first SetValue is skipped, so every check that reads the value it would have set must fail.")
CFG_FLAG(selftest_break_quoting, "selftest_break_quoting", "dev", false, "VOTVCOOP_SELFTEST_BREAK_QUOTING",
    "Red arm of the quoting selftest: its first check writes its line unquoted, so the ;-value reads back cut and the check must fail.")
CFG_FLAG(selftest_break_announce, "selftest_break_announce", "dev", false, "VOTVCOOP_SELFTEST_BREAK_ANNOUNCE",
    "Red arm of the announce selftest: its changed check compares a value with itself, so it must fail.")
CFG_FLAG(selftest_break_server_id, "selftest_break_server_id", "dev", false, "VOTVCOOP_SELFTEST_BREAK_SERVER_ID",
    "Red arm of the server_profile selftest: its first id case expects the wrong answer, so it must fail.")
CFG_INT(selftest_runtime_probe, "selftest_runtime_probe", "dev", 0, 0, 9, "VOTVCOOP_SELFTEST_RUNTIME_PROBE",
    "The row the runtime-layer selftest sets and reads; nothing else reads it.")
CFG_FLAG(selftest_break_commands, "selftest_break_commands", "dev", false, "VOTVCOOP_SELFTEST_BREAK_COMMANDS",
    "Red arm of the commands selftest: its first line case expects the wrong word count, so it must fail.")
CFG_FLAG(selftest_break_bug_report, "selftest_break_bug_report", "dev", false, "VOTVCOOP_SELFTEST_BREAK_BUG_REPORT",
    "Makes the bug-report selftest fail one check on purpose (a red arm).")
CFG_FLAG(selftest_break_atomic_file, "selftest_break_atomic_file", "dev", false, "VOTVCOOP_SELFTEST_BREAK_ATOMIC_FILE",
    "Makes the atomic-file selftest fail one check on purpose (a red arm).")
CFG_FLAG(selftest_break_stat_orders, "selftest_break_stat_orders", "dev", false, "VOTVCOOP_SELFTEST_BREAK_STAT_ORDERS",
    "Makes the stat-order wire selftest fail one check on purpose (a red arm).")
CFG_FLAG(selftest_break_build_trust, "selftest_break_build_trust", "dev", false, "VOTVCOOP_SELFTEST_BREAK_BUILD_TRUST",
    "Makes the build-trust selftest fail one check on purpose (a red arm).")
CFG_FLAG(build_trust_test_key, "build_trust_test_key", "dev", false, "VOTVCOOP_BUILD_TRUST_TEST_KEY",
    "Trust the build-trust selftest's TEST key as a release key on this peer, so a rig build signed with it reads "
    "as a release here. Never set on a player's install.")
CFG_STRING(build_claim_file, "build_claim_file", "dev", "", "VOTVCOOP_BUILD_CLAIM_FILE", false,
    "What this peer says about its build, in place of its own main.dll.sig. none: its hash with no signature. An "
    "absolute path: the hash and signature of that file, taken only when the test key signed it over a hash that "
    "begins with TEST. Read once at start.")
CFG_ROWFLAGS(build_claim_file, kRowPersonText)
CFG_ENUM(buildmark_drill, "buildmark_drill", "dev", "off", "off|list|send|page|browser", "VOTVCOOP_BUILDMARK_DRILL",
    "Drill of the build mark. list: prints each player's mark from the roster when it changes, and the Players page's "
    "picked player while it is open. send (the host): the same, and one BuildSignature to a client whose world is ready. "
    "page (a client): the same, and opens the Players page and picks the host's card, then its own. browser (solo, main "
    "menu, drill_cursor on, build_trust_test_key on, net.master_custom at tools/fake_master.py --build-marks): picks each "
    "of its rows and reads More info's Multivoid line; says 'rig: VERDICT buildmark-browser'. Writes nothing.")
CFG_ENUM(buildmark_red, "buildmark_red", "dev", "off", "off|trust|row|hash|browser|size", "VOTVCOOP_BUILDMARK_RED",
    "Developer red arm of the build mark's proof: never set on a player's install. trust: a host takes any signature as "
    "good. row: a host leaves a player's mark out of the roster row. hash: a host marks by an equal hash instead of a "
    "signature. browser: a server list row's claim is not checked. size: a host takes a signature of any size.")
CFG_FLAG(selftest_break_identity, "selftest_break_identity", "dev", false, "VOTVCOOP_SELFTEST_BREAK_IDENTITY",
    "Makes the identity selftest's key-write case fail on purpose (a red arm).")
CFG_ENUM(subject_drill, "subject_drill", "dev", "off", "off|insert|own|carry|carryred", "VOTVCOOP_SUBJECT_DRILL",
    "Drill (BOTH peers), a remote action never takes the local player as its subject. insert: before any "
    "client's world is ready the host spawns two drives; the joined client walks to the nearer, grabs it "
    "with the use key's chain and holds it, and once the host has seated the other in the desk's play "
    "slot the client's grab must still hold. own: the client grabs the host's one drive the same way and "
    "seats it in its own play slot, and its grab must end there, as single player's does. carry, on the saved "
    "world: the host empties the desk's play slot, the client carries its nearest drive to the play port by "
    "hand, latches its own slot and holds the drive in its port, and the host's port must refuse the carried "
    "mirror, which the host's '[subject_drill] host DONE' line judges; carryred is its control. Run insert and "
    "own on a fresh host world; the client's '[subject_drill] client DONE' line ends them.")
CFG_FLAG(deck_selftest, "deck_selftest", "dev", false, nullptr,
    "Autonomous selftest: tape deck playback sync.")
CFG_FLAG(drive_selftest, "drive_selftest", "dev", false, "VOTVCOOP_DRIVE_SELFTEST",
    "Autonomous selftest: drive rack digest instrument.")
CFG_FLAG(rack_birth_drill, "rack_birth_drill", "dev", false, "VOTVCOOP_RACK_BIRTH_DRILL",
    "Drill (BOTH peers): once a client's world is ready the host spawns a drive rack holding four rows; the client "
    "must hold them and send the host no op. Lines tagged [RACK-BIRTH]; the client's DONE line ends it.")
CFG_FLAG(burn_revive_drill, "burn_revive_drill", "dev", false, "VOTVCOOP_BURN_REVIVE_DRILL",
    "Drill (the CLIENT): the player is set on fire, dies, and must be revived not burning. Lines tagged "
    "[BURN-REVIVE]; the client's DONE line ends it.")
CFG_FLAG(desk_snd_selftest, "desk_snd_selftest", "dev", false, nullptr,
    "Autonomous selftest: desk sound mirror.")
// The container rows (selftest, join drill and its red arms, opener probe, view drill): their own file, one concept,
// included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_container.inc"
// The pr64 drill's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_pr64.inc"
CFG_FLAG(hand_drop_selftest, "hand_drop_selftest", "dev", false, "VOTVCOOP_HAND_DROP_SELFTEST",
    "Autonomous selftest: a prop through a player's hotbar HAND and back out -- pick it up with "
    "the game's own verb, drop it, first with the host holding and then with the client, twice "
    "each. The verdict is the watching peer's census of the keyed props around the holder before "
    "and after: a prop that does not come back is the release the other peer never received. It "
    "MUTATES the world, so it is armed per run from the environment.")
CFG_FLAG(run_and_wait_selftest, "run_and_wait_selftest", "dev", false, "VOTVCOOP_RUN_AND_WAIT_SELFTEST",
    "Autonomous selftest: the one game-thread wait driven through its five endings -- an answer, no "
    "answer, a fault, a C++ throw and a call on the game thread itself -- once per process. Its faults "
    "are provoked on purpose and logged as ERRORs its verdict names, so arm it for one run.")
CFG_FLAG(world_singleton_parity, "world_singleton_parity", "dev", false, "VOTVCOOP_WORLD_SINGLETON_PARITY",
    "Probe: once per world, the menu's included, the object index's loaded-class lookup and the world "
    "singleton checked against the whole-array walks they replace, one row per name and a verdict. "
    "Read-only; the walks it makes for the comparison are its own.")
CFG_FLAG(function_lookup_parity, "function_lookup_parity", "dev", false, "VOTVCOOP_FUNCTION_LOOKUP_PARITY",
    "Probe: once per world, every function a class owns, found by one walk of the object array, "
    "looked up by its class and name through reflection::FindFunction's own-list read; mismatches "
    "named, and a verdict. Read-only; the pass renders every function's name, a visible hitch.")
CFG_FLAG(end_play_probe, "end_play_probe", "dev", false, "VOTVCOOP_END_PLAY_PROBE",
    "Probe: every actor's end of play counted by reason, and each destroyed one matched to the "
    "K2_DestroyActor call it ran inside; the ends with no such call, and the calls with no end, named "
    "by class every 30 s. Read-only.")
CFG_FLAG(puppet_reg_probe, "puppet_reg_probe", "dev", false, "VOTVCOOP_PUPPET_REG_PROBE",
    "Probe (BOTH peers): each remote player's puppet judged at its begin-play and at its end of play -- "
    "registered in the player registry or not -- one [PI-0] line per puppet life. Read-only.")
CFG_FLAG(pi0_selftest, "pi0_selftest", "dev", false, "VOTVCOOP_PI0_SELFTEST",
    "Autonomous selftest (HOST): a Player Element whose puppet was cleared keeps its id when the retry's "
    "puppet is registered -- one [PI-0-SELFTEST] line, on a spare peer slot, the registry left as found.")
CFG_FLAG(hurt_flash_gc_probe, "hurt_flash_gc_probe", "dev", false, "VOTVCOOP_HURT_FLASH_GC_PROBE",
    "Probe (the peer that draws a puppet): a garbage collection is forced as each hurt flash starts, and "
    "the class of slot 0's material on both body meshes is logged before the flash and after its restore "
    "-- one [HFG] line each -- so a skin material collected during the flash shows as a changed class; "
    "a collected picture does not, hurt_tint_drill compares those.")
CFG_FLAG(death_seam_census, "death_seam_census", "dev", false, "VOTVCOOP_DEATH_SEAM_CENSUS",
    "Probe: every element end the death seam announces, one [DEATH] line each -- the element's type "
    "and id, mirror or local, destroyed or streamed out, and its class -- to pair with the lanes' own "
    "death detections. Read-only.")
CFG_FLAG(damage_probe, "damage_probe", "dev", false, "VOTVCOOP_DAMAGE_PROBE",
    "Probe (BOTH peers): every call of the player's damage verb, one [DMG] line each -- this machine's "
    "own player or a peer's puppet, the amount, the source's class and the calling Blueprint function. "
    "Read-only.")
CFG_FLAG(player_damage_no_refusal, "player_damage_no_refusal", "dev", false, "VOTVCOOP_PLAYER_DAMAGE_NO_REFUSAL",
    "Developer: never refuse damage or ignite on a peer's puppet (the dmghazard probe's red).")
CFG_FLAG(event_drill, "event_drill", "dev", false, "VOTVCOOP_EVENT_DRILL",
    "Drill (BOTH peers): the host fires the meteor shower before the client's world is up (the join "
    "snapshot carries it) and then through the scheduler itself (the clock set to day 2 00:18), then "
    "solar, arirGraff_0 and enasus by the dev fire; the client's DONE line counts the showers and the "
    "fires it replayed. MUTATES the world (the clock, the events), so it is armed per run.")
CFG_FLAG(egg_drill, "egg_drill", "dev", false, "VOTVCOOP_EGG_DRILL",
    "Drill (BOTH peers): once the client's world is up the host fires eggvasion (121 eggs, the "
    "npc lane's largest population); the client says how many NPC mirrors it holds every 5 s and "
    "DONE 30 s after more than 100 exist, so the run's [perf] lines show what the eggs cost it. "
    "MUTATES the world (an event), so it is armed per run.")
CFG_ENUM(command_drill, "command_drill", "dev", "off", "off|on|red|grant|grantred|hostdeny|spot|goto|gotored|gotodeny|gotostate|perm|permred",
    "VOTVCOOP_COMMAND_DRILL",
    "Commands drill: once its world is ready, this peer submits /help and an unknown command, then a "
    "line one byte too long for a request (and, on the host, one of exactly the limit), then (a "
    "client) six unknown commands at once, and checks the replies in order. red expects a wrong first "
    "line, so it must fail. grant / grantred: a client runs a command and reports whether the host's "
    "permissions allowed it (grant: one the rig's fixture grants; grantred: one it does not); hostdeny: "
    "the host runs a command its own permission file denies it and reports the refusal; spot: the host "
    "alone, with [dev] spots on, saves the place it stands at by /save. goto / gotored "
    "/ gotodeny / gotostate (the host, a client and a second client that stands; the host grants the client "
    "the tp nodes with /mv and revokes them at the end, gotodeny grants nothing): players "
    "are moved to players by /tp and /tphere and the peer that ran the command judges it; gotored "
    "expects the host's pose and must fail; gotodeny expects both refused; gotostate logs what /tp does "
    "to a standing, ragdolled and dead caller, and that a seated caller is refused and stays. perm / "
    "permred (the host and a client): the host grants the client multivoid.kick with /mv and takes it "
    "back; the client sees the projected bit set, then clear, in the host's writes, with no rejoin; "
    "permred makes the host send the bits from before the grant, so the client fails at its first "
    "write after the grant.")
CFG_ENUM(mv_drill, "mv_drill", "dev", "off", "off|on|red", "VOTVCOOP_MV_DRILL",
    "Drill (BOTH peers): /mv end to end -- on runs the script, red expects a wrong reply at step 5.1.")
CFG_ENUM(stats_probe, "stats_probe", "dev", "off", "off|on|red", "VOTVCOOP_STATS_PROBE",
    "Probe (BOTH peers): every player stat read, written and restored inside one frame, and the game's "
    "status effects added, listed and removed -- red expects a wrong Health read-back and two bloodLoss entries.")
CFG_ENUM(stat_order_drill, "stat_order_drill", "dev", "off", "off|on|red|redjoin", "VOTVCOOP_STAT_ORDER_DRILL",
    "Drill (the HOST): order and query a client's stats and effects and check every answer -- red expects a wrong "
    "answer, redjoin the host's effect on the joiner.")
CFG_ENUM(bug_report_drill, "bug_report_drill", "dev", "off", "off|on|red|names|namesred", "VOTVCOOP_BUG_REPORT_DRILL",
    "The bug-report drill: plants values, saves a report, opens it and judges it (red: plants an address unmarked). "
    "names (BOTH peers, each with its own distinctive net.nick, the host with net.lobby_name and net.description set and a "
    "save slot of a distinctive name): the host kicks the client with a reason, then each peer saves a report and a control "
    "report with the name rules off, and prints where; judge_zips.py judges the four zips. namesred types the own name into the form.")
// The cheat tools drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_cheat.inc"
#include "coop/config/config_registry_rows_dev_rights.inc"
#include "coop/config/config_registry_rows_dev_world_cheats.inc"
#include "coop/config/config_registry_rows_dev_spawn_menu.inc"
CFG_ENUM(grants_drill, "grants_drill", "dev", "off", "off|grant|none|hostdeny", "VOTVCOOP_GRANTS_DRILL",
    "The local grants drill: checks this machine's dev grants against an arm's expectation.")
CFG_ENUM(grants_drill_expect, "grants_drill_expect", "dev", "same", "same|grant|none|hostdeny",
    "VOTVCOOP_GRANTS_DRILL_EXPECT", "Judges the grants drill against another arm's expectation (a red arm).")
CFG_ENUM(remover_drill, "remover_drill", "dev", "off", "off|granted|withheld", "VOTVCOOP_REMOVER_DRILL",
    "Drill (BOTH peers): the tool gun's remover pressed by a client at props the host spawned about its puppet, "
    "each peer judging its own copies. granted: one prop, six presses at once on another, every distinct ring prop in "
    "sight one after another, then a creature the remover cannot remove -- the props must go on both peers and the "
    "creature stay. withheld: one prop, which the host's permissions refuse to this client and which must stay on "
    "both peers. The client ends with a chat line the host judges at.")
// The chat and interface-language drills and the chat drill's red arms: their own file, one concept, included as _dev_join.inc is.
#include "coop/config/config_registry_rows_dev_chat.inc"
CFG_FLAG(wire_census, "wire_census", "dev", false, "VOTVCOOP_WIRE_CENSUS",
    "Developer: log the wire census every second (the wirewindow probe).")
CFG_FLAG(traffic_census, "traffic_census", "dev", false, "VOTVCOOP_TRAFFIC_CENSUS",
    "Developer: log what this peer receives, by kind in packets and bytes, every ten seconds.")
CFG_FLAG(ban_drill, "ban_drill", "dev", false, "VOTVCOOP_BAN_DRILL",
    "Ban drill (host only): when a client has finished joining, ban slot 1 once through the "
    "moderation verb and report whether the ban was stored and the seat closed. It writes the "
    "host's bans.json: run it under lane.py prove, which restores the server folders, never in a "
    "plain smoke.")
CFG_FLAG(ban_drill_stale_token, "ban_drill_stale_token", "dev", false, "VOTVCOOP_BAN_DRILL_STALE_TOKEN",
    "Ban drill's red arm: aim the ban with a generation one past the slot's, so the token check "
    "refuses it and the drill reports FAIL.")
CFG_ENUM(settings_drill, "settings_drill", "dev", "off", "off|nameplate|nickcolor|flags|voicemode|voicevolume|server|serverjoin|serverred|servercmd|servercmdred|servercmdspellred|red", "VOTVCOOP_SETTINGS_DRILL",
    "Developer: a settings step after the session starts, one token per step; the server steps (server, "
    "serverjoin, serverred, servercmd, servercmdred, servercmdspellred) exercise the host's voice range, each red by a designed failure. "
    "nameplate: the "
    "nameplate row to hidden (the client logs both announces). nickcolor: the nick colour to the "
    "per-surface default. flags: the shared-work lines' row to off and the netstats flag on. "
    "voicemode: voice.mode to activation. voicevolume: voice.volume to 0.50. "
    "server: after the client's world is up the host sets voice.distance_cm to 6000, then resets it; "
    "the client's log shows each value arrive. serverjoin: the host sets it before any client "
    "connects, so the joiner's snapshot carries it, and resets after the joiner's world is up. "
    "serverred: server with the set skipped, so the host's probe prints its FAIL line. "
    "servercmd: the server step through /set and /reset, with a respell of the set value between them; "
    "servercmdred: a /set the command refuses (a local row named). "
    "servercmdspellred: as servercmd, its respell step a real change (6001), so the client announces it "
    "where servercmd forbids it. "
    "red: the nameplate step with its set skipped, so the probe's FAIL line prints.")
CFG_ENUM(mannequin_drill, "mannequin_drill", "dev", "off", "off|spawn|red|walker|no_row|no_brain_gate|no_drive_claim|no_gaze_route|no_level|no_loss|no_delivery|no_join_state|kind|kind_exact|no_other_viewer", "VOTVCOOP_MANNEQUIN_DRILL",
    "Drill (the host and the clients), the walking mannequin. spawn: once the client's join is over the host spawns one native walker (it opens doors, is saved with the world and returns angry after a load) and both peers log what they see of it once a second, the host for 20 samples. red: the same without the spawn call, so the sampler must report that no walker appeared: the drill's control. walker: the three-peer drill on the host's two walkers, ended by `rig: VERDICT mannequin` on the host: the client's spawner is refused (step 1), its copy follows the host's walker by the drive stream (2), there is no step 3 (a walker's keep of its target cannot be observed in a run), the hunted client's gaze stops the walker and its look away lets it go (4), any player's look stops it, an observer's and then the host's (9, after 4), the walker's hit lands on the client (6), the client leaves and the walker loses it (5), and the client that comes back is sent the walker's state (7), and in that rejoined life the host runs the mannequin spawner's own tick down its statue route (the day number and the roll written, then restored) and the client must lose the swapped stand and gain the broken prop and the walker (8). Run it with the rig's --observer (a second client, the observer of step 9, that also keeps the session alive, so the first client's leave is not the last one and the host runs that slot's own leave, step 5), --rejoin, --rejoin-marker 'mannequin-drill: REJOIN MARKER' and --rejoin-env VOTVCOOP_MANNEQUIN_DRILL_REJOIN=1 (the second life reads the state row). The reds are the walker drill with one mechanism off, set on ALL peers: no_row (the client's spawner row, step 1 must FAIL), no_brain_gate (the copy thinks, step 2 must FAIL), no_drive_claim (the host's walker is not claimed into the drive stream, step 2 must FAIL), no_gaze_route (the host does not answer the walker's gaze reads for a client's look, step 4 must FAIL), no_level (after step 4's aim a client never takes a 'seen' back, step 4 must FAIL), no_delivery (the walker's hit on a client is sent nowhere, step 6 must FAIL), no_loss (a leaving player's walkers are not told, step 5 must FAIL), no_join_state (a joiner is sent no walker state, step 7 must FAIL), no_other_viewer (the host counts only the hunted player's look, step 9 must FAIL). kind: the host alone spawns the game's prop_wAlien_C (a subclass of the walker, none in a fresh game), and once the object index has announced its birth asks the walker lane's lister and recogniser about it: `rig: VERDICT mannequin-kind PASS` when both take it. kind_exact is its red: the lane is put back to the exact class and the same run must say FAIL.")
CFG_FLAG(floppy_selftest, "floppy_selftest", "dev", false, "VOTVCOOP_FLOPPY_SELFTEST",
    "Autonomous selftest: the disc-into-server media transfer -- a client insert the host tries to "
    "eject, the mirror of that, and a client insert the same client ejects. It MUTATES the world "
    "(it inserts, ejects, and seeds discs when the world has none), so arm it from the environment "
    "for one run rather than leaving it here. Set it on BOTH peers; each drives its own role.")
CFG_FLAG(hookdrag_selftest, "hookdrag_selftest", "dev", false, "VOTVCOOP_HOOKDRAG_SELFTEST",
    "Autonomous selftest: a prop dragged by a hook. The planting peer plants a hook into the "
    "nearest keyed physics prop to itself, walks out and back with the bot director so the "
    "constraint drags it, then drops the hook; the other peer takes the prop that hook bites, "
    "and both log its position on one clock. It MUTATES the world, so arm it from the "
    "environment for one run, on BOTH peers.")
CFG_ENUM(hookdrag_role, "hookdrag_role", "dev", "host", "host|client|both", "VOTVCOOP_HOOKDRAG_ROLE",
    "Which peer plants the hook in the hookdrag selftest: the host (the driven-prop channel alone), "
    "the client (the host ties the client's hook on its mirror), or both (each into the nearest "
    "prop to itself: two host constraints on one body when they stand together). Set the same "
    "value on BOTH peers.")
CFG_FLAG(inventory_selftest, "inventory_selftest", "dev", false, nullptr,
    "Autonomous selftest: player inventory sync. It appends container slots to the running world's save object.")
CFG_FLAG(starterkit_test, "starterkit_test", "dev", false, nullptr,
    "Autonomous selftest: starter kit issuance.")
CFG_FLAG(reseed_orphan_selftest, "reseed_orphan_selftest", "dev", false, nullptr,
    "Autonomous selftest: save-identity reseed/orphan handling.")
CFG_FLAG(roster_token_selftest, "roster_token_selftest", "dev", false, nullptr,
    "Autonomous selftest (HOST): when a peer slot changes hands, prove a token captured from the "
    "previous occupant is refused -- the ban that must never land on their successor.")
CFG_FLAG(roster_drop_empty_rows, "roster_drop_empty_rows", "dev", false, nullptr,
    "Fault injection (CLIENT): discard every inbound roster row that says a slot is EMPTY, so a "
    "departure can only be learned from the successor's row. Proves absence is never needed.")
CFG_FLAG(pile_delta_probe, "pile_delta_probe", "dev", false, nullptr,
    "Diagnostic probe: trash pile delta events.")
CFG_FLAG(garbage_pickup_probe, "garbage_pickup_probe", "dev", false, nullptr,
    "Diagnostic probe: garbage pickup path.")
CFG_FLAG(garbage_rejoin_drill, "garbage_rejoin_drill", "dev", false, "VOTVCOOP_GARBAGE_REJOIN_DRILL",
    "Drill (BOTH peers; run with mp.py --rehost): the client keeps its process across the host's restart, and in the second "
    "world a garbage container's ReceiveTick must still be cancelled (red: garbage_match_pointer).")
CFG_FLAG(garbage_match_pointer, "garbage_match_pointer", "dev", false, "VOTVCOOP_GARBAGE_MATCH_POINTER",
    "Red arm for the garbage rejoin drill (CLIENT): the garbage container is known by its class's pointer as the install "
    "found it, so after a second join its body runs again.")
CFG_FLAG(world_actor_trace, "world_actor_trace", "dev", false, nullptr,
    "Diagnostic trace: the client-side world-actor mirror drive, once a second per mirror. Costs "
    "two extra location reads per mirror per second while on.")
// The grime lane's rows (its log, drills and red arms): their own file, one concept.
#include "coop/config/config_registry_rows_dev_grime.inc"
CFG_FLAG(interactable_log, "interactable_log", "dev", false, nullptr,
    "Diagnostic logging for the interactable channel.")
CFG_FLAG(channel_shadow_probe, "channel_shadow_probe", "dev", false, "VOTVCOOP_CHANNEL_SHADOW_PROBE",
    "Diagnostic probe beside the keyed interactable lanes, which send at their verbs: polls each indexed "
    "device every tick and says, as a SHADOW MISS, a change the lane neither sent nor applied. Sends nothing.")
CFG_FLAG(client_model_probe, "client_model_probe", "dev", false, nullptr,
    "Diagnostic probe: client-side model/skin state.")
CFG_FLAG(delivery_census, "delivery_census", "dev", false, nullptr,
    "Diagnostic census: delivery spawn events.")
CFG_FLAG(store_table_probe, "store_table_probe", "dev", false, nullptr,
    "Diagnostic census: which mechanism can read a list_store row (one-shot).")
CFG_FLAG(order_selftest, "order_selftest", "dev", false, "VOTVCOOP_ORDER_SELFTEST",
    "Selftest (BOTH peers): once a client's world is up it places a real shop order through the game's own "
    "shop, so host-side pricing is exercised; once a client's world is ready the host makes the day cycle's "
    "own daily order, a world event's, whose items the queue mirror carries by class. The client's DONE line "
    "says whether that order reached its queue with every item built. Lines tagged [order_selftest].")
CFG_FLAG(order_probe, "order_probe", "dev", false, "VOTVCOOP_ORDER_PROBE",
    "Probe (BOTH peers): logs each write of the delivery order queue (makeAnOrder with its caller, addOrderCart, removeOrderCart), the drone's sendShop, checkOrders and compileOrder, and the day cycle's hourly call that makes the daily order. Lines tagged [ORDER-PROBE].")
CFG_FLAG(flashlight_log, "flashlight_log", "dev", false, nullptr,
    "Diagnostic logging for flashlight/item-activate sync.")
CFG_FLAG(kerfur_census, "kerfur_census", "dev", false, nullptr,
    "Diagnostic census: kerfur units and their identity records.")
CFG_FLAG(object_overlay, "object_overlay", "dev", false, nullptr,
    "Object labels: a label over each nearby object. The object_overlay_* rows choose what a label says and how far "
    "the labels reach.")
CFG_FLAG(puppet_head_probe, "puppet_head_probe", "dev", false, nullptr,
    "Diagnostic probe: puppet head/aim pose.")
CFG_FLAG(native_pile_inert_probe, "native_pile_inert_probe", "dev", false, nullptr,
    "Diagnostic probe: native pile inertness on clients.")
CFG_FLAG(spawn_order_probe, "spawn_order_probe", "dev", false, nullptr,
    "Diagnostic probe: actor spawn ordering.")
CFG_FLAG(food_clock_probe, "food_clock_probe", "dev", false, "VOTVCOOP_FOOD_CLOCK_PROBE",
    "Diagnostic probe (BOTH peers): what a food's save record does to its own state on arrival. "
    "Aprop_food_C::loadData catches the food up against a timestamp the SENDER wrote with its own "
    "world clock, so this prints the two clocks, their difference, and how far the temperature and "
    "ripeness moved because of it.")
CFG_FLAG(lookat_churn_probe, "lookat_churn_probe", "dev", false, "VOTVCOOP_LOOKAT_CHURN_PROBE",
    "Diagnostic probe (BOTH peers): how often the look-at set the interaction UI is rebuilt from "
    "changes while the aim holds still, and which of its five fields moves. A held aim should "
    "change nothing; every change past the first is one visible reset of the hovertext and the "
    "action list, and the interval between them names the timer behind it.")
CFG_FLAG(rollover_watch, "rollover_watch", "dev", false, "VOTVCOOP_ROLLOVER_WATCH",
    "Diagnostic probe (BOTH peers): the world clock's day rollover. Watches the roll's own verbs "
    "(the dish hash codes, the task shuffle, the Bad Sun), the minute and hour pulses and every "
    "Blueprint bound to them, and prints each peer's day number and a digest of the 24 hash codes "
    "whenever the day changes. Read-only; it never refuses a call.")
CFG_ENUM(midnight_drill, "midnight_drill", "dev", "off", "off|awake|asleep|cheat|mode5|malformed|joinwindow",
    "VOTVCOOP_MIDNIGHT_DRILL",
    "Drill (BOTH peers, with rollover_watch), once a client's join is over. awake and asleep: the "
    "host sets its clock just short of midnight; awake: both peers stay up; asleep: the host goes to "
    "bed and the client follows once it sees the host asleep, so the midnight falls inside the host's "
    "own fast-forward (each peer sleeps on its own). cheat: the host leaves its "
    "clock alone and the client writes a day onto its own, three times, as the cheat menu's day "
    "button does. mode5: each peer spawns game mode 5's master, which resets the day every second, "
    "and the client says whether its own reset kept running. malformed: the host puts three clock "
    "samples whose day is not a number, and the client's log says where each was refused. joinwindow: "
    "the host sets its clock just short of midnight once it has taken a joiner's world, so the midnight "
    "falls inside the join, and both peers print their dishes' hash digest; equal is a pass. Run it on a "
    "fresh host world; every refused step is logged and ends the arm as invalid.")
// The sleep lane's drills and the sleep speed-up's red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_sleep.inc"
#include "coop/config/config_registry_rows_dev_sleep_events.inc"
CFG_ENUM(badsun_drill, "badsun_drill", "dev", "off", "off|clock|midnight|spawn|cheat|join|end|absent_stale", "VOTVCOOP_BADSUN_DRILL",
    "Drill (BOTH peers), the Bad Sun: does a peer's own loaded copy go "
    "active by its own clock. clock, join and end need the save that holds one saved Bad Sun, the slot s_rig_badsun "
    "(VOTVCOOP_RIG_SLOT=s_rig_badsun: the everyday rig slot had it removed by tools/rig_strip_class.py); the others a fresh host world. clock: the host parks the clock at 05:00 at hosting and sets 06:30 once a "
    "client's join is over; each peer reads its count of live copies (it must be 1), its copy's widget "
    "and its place in the active events' senders, and its own clock every second, from before 07:00; "
    "the copy must stay inactive until the clock reads 07:00 and be active by both tests within 15 s "
    "after it. Each peer ends on a verdict line ([BADSUN-DRILL] clock <role> PASS|FAIL|INCONCLUSIVE; "
    "INCONCLUSIVE: the save's copy was active at hosting, or the peer did not see its clock cross 07:00). "
    "midnight, spawn, cheat, join, end and absent_stale: whether the host's existence of a Bad Sun reaches "
    "each peer's own copies through the lane (the day edge's in-graph spawn, the host's call, a client's own refused "
    "call, a joiner's seed, the end by the host's clock, a stale copy in a joiner's blob); each arm's set-up "
    "and verdicts are in src/coop/dev/badsun_drill_shared.h, and each ends on its verdict line.")
CFG_ENUM(event_relay_drill, "event_relay_drill", "dev", "off", "off|on", "VOTVCOOP_EVENT_RELAY_DRILL",
    "Drill (BOTH peers, one run, one rejoin), the host's creature events in a client's event count: the host "
    "spawns an inert krampus 15 m above itself once the client's join is over; the client reads its mirror's "
    "copies in the gamemode's event senders (it must be 1, the relay's one), its count and the game's getEvent, "
    "tells the host by chat, and rejoins and reads the same; the host then destroys the krampus and the client's "
    "count must fall by one while the host's returns to where it began. Each step ends on a [EVR] PASS or "
    "[EVR] FAIL line (src/coop/dev/event_relay_drill.cpp); a step that does not come is a FAIL after 60 s.")
CFG_ENUM(creature_hit_drill, "creature_hit_drill", "dev", "off", "off|zombie|fossilhound", "VOTVCOOP_CREATURE_HIT_DRILL",
    "Drill (BOTH peers, one run), a parked creature's hit and a client's hit on it: the host spawns the creature "
    "300 cm in front of the client's puppet once the client's join is over; its hits on the puppet must reach the "
    "client three times and none may come from the mirror's own copy; then the client, with an empty hand and "
    "then with an axe, calls the mirror's addDamage, and the host must refuse the first and judge the rest until "
    "its creature dies and the mirror is destroyed. The fossilhound arm adds the mirror's own per-viewer event. "
    "Each step ends on a [CHD] PASS or [CHD] FAIL line (src/coop/dev/creature_hit_drill.cpp); a step that does "
    "not come is a FAIL after 60 s.")
CFG_ENUM(world_roll_drill, "world_roll_drill", "dev", "off",
    "off|eye_host|eye_client|eye_join|jelly_host|jelly_client|jelly_join|redsky_host|redsky_client|redsky_join",
    "VOTVCOOP_WORLD_ROLL_DRILL",
    "Drill (BOTH peers), the day's world rolls: each a host roll that must cross and a client's own that "
    "must be refused. eye_host: once a client's join is over the host's sky runs setEye(true), as its noon "
    "roll would, and the client's copy must show the eye within 20 s; eye_client: the joined client runs "
    "its own setEye(true) and the gate must refuse it, its copy's eye unchanged; eye_join: the host's sky "
    "runs setEye(true) before any client's world is ready, and the joiner's copy must show it. jelly_host: "
    "once a client's join is over the host's jellyfish path spawns, as its 18:00 roll would, and the "
    "client's copy must show the seven fish as mirrors within 20 s and see them leave with the host's run; "
    "jelly_client: the joined client's own spawn must leave its path's list as it was; jelly_join: the "
    "host's run is under way before any client's world is ready. redsky_host: once a client's join is over "
    "the host's gamemode runs its noon toggle twice, starting a red sky and ending it, and the client's "
    "copy must see both edges within 20 s; redsky_client: the joined client's own toggle must be refused, "
    "its sky unchanged; redsky_join: the host's red sky stands before any client's world is ready, the "
    "joiner's copy must show it within 20 s, and then the joiner's own toggle, as its noon would run it with "
    "a red sky live, must be refused, its sky still red. Run it on a fresh host world; every refused step is "
    "logged and ends the arm as invalid.")
CFG_FLAG(particle_workers_red, "particle_workers_red", "dev", false, "VOTVCOOP_PARTICLE_WORKERS_RED",
    "Developer red arm: never set. The colliding particles stay on the engine's worker threads, so a particle component "
    "stopped inside the physics step can hang the game for good.")
CFG_ENUM(strike_drill, "strike_drill", "dev", "off", "off|on", "VOTVCOOP_STRIKE_DRILL",
    "Drill (BOTH peers, one client), lightning: the host forces rain and bears three lightning analyzers, on "
    "sand, 5 m from the client's puppet and 5 m from itself; each strike must cross to the client, do nothing "
    "to its world and be heard sparking first, and the near one must hurt it once. Then the client's own "
    "church roll must be refused, and the host's must reach the client's puppet. It ends on 'rig: VERDICT "
    "strike'.")
CFG_ENUM(strike_red, "strike_red", "dev", "none", "none|no_send|own_damage|own_roll|host_only|no_sparks|visited",
    "VOTVCOOP_STRIKE_RED",
    "Drill red arms (BOTH peers) of strike_drill, each of which must make it FAIL: no_send, the host does not "
    "send its strikes; own_damage, a client's strikes are not muted; own_roll, a client's church roll is not "
    "refused; host_only, a roll picked for a client serves no one; no_sparks, the analyzer's sparks are not "
    "sent. visited is level_visit_drill's: the storm picks a player in a visited map too, and its client, host and "
    "alone arms must FAIL.")
CFG_ENUM(pry_drill, "pry_drill", "dev", "off", "off|host|client|join",
    "VOTVCOOP_PRY_DRILL",
    "Drill (BOTH peers): a stuck pryable (a sign, a torch holder) pried off its wall by its own "
    "crowbarOpen, with no crowbar. host: the host pries once a client's join is over, after the client "
    "runs its copy's hand unstick, which a pryable refuses with its 'Tool required' hint. client: the "
    "client pries and the host watches. join: the host pries while a joiner is still loading. Both peers "
    "print every pryable they have and every change of one.")
// The crowbar pry drill and its red arm: their own file, one concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_crowbarpry.inc"
// The oven repair drill's row: its own file, one concept, included as _dev_crowbarpry.inc is above.
#include "coop/config/config_registry_rows_dev_fixtures.inc"
CFG_FLAG(recycled_slot_drill, "recycled_slot_drill", "dev", false, "VOTVCOOP_RECYCLED_SLOT_DRILL",
    "Drill (either peer): once the local pawn and the object index are up, stage an object slot the "
    "engine recycled on the pawn's root component -- a queued birth naming the slot's old class, and a "
    "stale listing -- then dispatch the actor location read on the component, whose read faults inside "
    "the engine. One verdict line per half, then DONE.")
// The kerfur drills: their own file, one concept, included as _dev_key_index.inc is above.
#include "coop/config/config_registry_rows_dev_kerfur.inc"
CFG_ENUM(rig_verdict_selftest, "rig_verdict_selftest", "dev", "off", "off|pass|fail|invalid",
    "VOTVCOOP_RIG_VERDICT_SELFTEST",
    "Dev self-test (HOST): once a client's world is ready the host says 'rig: VERDICT rig-verdict-selftest "
    "PASS|FAIL|INVALID' (the value), once per connection life (said again after the host's last client left), so "
    "the rig's end-on-verdict watch can be shown all three endings with no drill: pass ends the run after the done "
    "grace, fail at once as a failure, invalid at once as inconclusive.")
CFG_ENUM(rig_flashlight, "rig_flashlight", "dev", "off", "off|on", "VOTVCOOP_RIG_FLASHLIGHT",
    "Dev (rig runs): with on, the local player holds a charged flashlight and its light is switched on through "
    "the game's own toggle at each world-up milestone (hosting, world-ready, joined, solo-world), and the charge "
    "is topped up every 20 s while it is lit, so a watcher sees what the peers walk through at night. The rig's "
    "launcher sets it on for every run except the hands-on session and a run whose environment sets one of "
    "VOTVCOOP_RUN_FLASHLIGHT_TEST, VOTVCOOP_RUN_FLASH_BATTERY, VOTVCOOP_RUN_BEAM_LOOK, VOTVCOOP_EQUIP_DRILL, "
    "VOTVCOOP_BLACKOUT_DRILL, VOTVCOOP_LIGHT_DRILL, VOTVCOOP_BADSUN_DRILL or VOTVCOOP_MIDNIGHT_DRILL; a value the "
    "caller sets wins. Logs 'flashlight_setup: rig light (<milestone>): ... -> ON'.")
CFG_ENUM(kerfur_serve_disc, "kerfur_serve_disc", "dev", "off", "off|on|swap|wh|busy", "VOTVCOOP_KERFUR_SERVE_DISC",
    "Measurement (BOTH peers, with kerfur_serve_drill=1): replaces the drill's legs A to C. The host sets a task of "
    "the day first, as the day's roll does (a fresh game has none, and the Omega would toss the disc out). The client "
    "walks to the host, takes a red disc in hand, aims at the host's Omega and presses get_reports through the "
    "player's own radial dispatch (useSelectedAction), which the seat sends to the host. It then says what its hand "
    "holds and how often the host's answer destroyed its disc, and the host says whether the Omega took a disc, "
    "whether the client's disc still stands on its side, and how many PropSpawn and PropDestroy messages the host's "
    "session accepted while the carried copy lived (a published copy would show there). It JUDGES: on expects the disc "
    "consumed once, no consume-miss, the Omega holding it and nothing published; swap takes a second disc into the "
    "client's hand right after the press (one consume-miss, no consume); wh holds the Wh disc the game refuses "
    "itself (the disc kept, the game's hint shown, no copy built); busy presses a second time with another disc in "
    "hand once the first was consumed (refused, the second disc kept, no new copy; the host stops its Omega's "
    "movement once it is on its job, so it stays in the client's aim). '[KERFUR-SERVE] leg D:' is the result line "
    "and it ends on 'rig: VERDICT kerfur-serve-disc PASS|FAIL|INVALID' (FAIL names the failing field, INVALID is a "
    "step that could not run or an answer that did not come).")
// The door, blackout, light and keypad drills: their own file, one concept.
#include "coop/config/config_registry_rows_dev_power_doors.inc"
CFG_FLAG(physmods_drill, "physmods_drill", "dev", false, "VOTVCOOP_PHYSMODS_DRILL",
    "Drill (BOTH peers), on an empty desk: the host plugs a module through the desk's plugInModule, the "
    "client plugs a second of that type into another slot, the host unplugs its own through the desk's E "
    "press, then the client unplugs its own the same way and plugs one of another type; the host's DONE "
    "line says whether its array holds that one module alone. A joiner whose desk already holds modules at "
    "its world-ready (a rejoin into the drill's world) plugs nothing and says what it loaded. Lines tagged "
    "[PHYSMODS-DRILL].")
CFG_FLAG(physmods_drill_radar, "physmods_drill_radar", "dev", false, "VOTVCOOP_PHYSMODS_DRILL_RADAR",
    "physmods_drill's legs on the four module slots of the desk's radar panel instead, on an empty radar; the client also checks "
    "that the host's colours module gave its own radar colours. Lines tagged [PHYSMODS-DRILL].")
CFG_FLAG(log_drill, "log_drill", "dev", false, "VOTVCOOP_LOG_DRILL",
    "Drill (one install, two processes): at boot each process says whose log it writes; one that found the usual "
    "log held passes when that log names another process. Run with mp.py twolog.")
CFG_STRING(throw_drill, "throw_drill", "dev", "", "VOTVCOOP_THROW_DRILL", false,
    "Drill (BOTH peers): a container a client throws keeps its contents on the host. run -- the host fills a backpack "
    "before the client's puppet, the client throws it, the host's copy must match; fish -- the same with a fishing "
    "crate, which stocks itself when born (its red: container_birth_stock=1 on the host); red and gone -- with "
    "container_birth_skip_slice=1 on the client, the copy stays empty (red) or the host kicks the thrower (gone). "
    "The host's DONE line ends it.")
CFG_FLAG(container_birth_stock, "container_birth_stock", "dev", false, "VOTVCOOP_CONTAINER_BIRTH_STOCK",
    "Developer red of the throw drill's fish mode (the HOST): never set. The host's copy of a container a client throws keeps its "
    "own loot, as before Ghezra/Multivoid issue #84, so a fishing crate stocks itself on every throw and the copy holds more "
    "records than the thrower's.")
CFG_FLAG(container_birth_skip_slice, "container_birth_skip_slice", "dev", false, "VOTVCOOP_CONTAINER_BIRTH_SKIP_SLICE",
    "Developer: a container this client throws sends no contents slice (the throw drill's red and gone).")
CFG_STRING(fall_drill, "fall_drill", "dev", "", "VOTVCOOP_FALL_DRILL", false,
    "Drill (BOTH peers): a host birth that falls lands on the client where it lands on the host. run -- the host "
    "drops a drive from 4 m once the client's world is ready; the client's DONE line ends it.")
CFG_FLAG(prop_fall_no_coast, "prop_fall_no_coast", "dev", false, "VOTVCOOP_PROP_FALL_NO_COAST",
    "Developer: a falling host birth is not streamed to the clients (the fall drill's red).")
// The prop-intent drills' rows (a client's point sack, hook take-back and nametag, judged by the host): their own file,
// one concept.
#include "coop/config/config_registry_rows_dev_prop_intent.inc"
CFG_ENUM(prop_syncer_drill, "prop_syncer_drill", "dev", "off", "off|kick|forge", "VOTVCOOP_PROP_SYNCER_DRILL",
    "Drill (host and BOTH clients, the same value; three peers): a client syncs a prop its own interaction moves. "
    "kick: the client in slot 1 walks to a keyed prop with the director, claims it, kicks it with the game's own "
    "physics and holds the claim for a second; the host and the client in slot 2 must each take at least three rows "
    "of its generation, see the prop travel, and rest within 5 cm / 3 deg of the client's pose. forge: the client in "
    "slot 2 also publishes rows for the kicked prop at its own place; the host must count them as from a non-syncer, "
    "admit none and still land on the client's pose. Lines tagged [PROP-SYNC]; the verdict is DONE PASS or FAIL:.")
CFG_ENUM(prop_syncer_red, "prop_syncer_red", "dev", "off", "off|refuse|no_relay|not_syncer", "VOTVCOOP_PROP_SYNCER_RED",
    "Developer red arm: never set. refuse (HOST): every claim is refused as paced, so the kick arm's client must fail. "
    "no_relay (HOST): an admitted client row is applied to the host's copy and never re-published, so the kick arm's "
    "observer must fail. not_syncer (HOST): the sender test of admission is skipped, so the forge arm's host must fail.")
CFG_INT(join_gate_red, "join_gate_red", "dev", 0, 0, 1, "VOTVCOOP_JOIN_GATE_RED",
    "Developer red arm: never set (HOST). 1 bypasses the join gate: a joining slot's sends are not held behind its "
    "snapshot, so the receive parks catch the seeds that precede their props, and the join drills' park counts go "
    "nonzero.")
CFG_INT(bind_wait_red, "bind_wait_red", "dev", 0, 0, 1, "VOTVCOOP_BIND_WAIT_RED",
    "Developer red arm: never set. 1 makes the bind wait refuse every hold, so a message for a prop whose bind is "
    "deferred is dropped and counted as never bound, so the drills that count what the wait replayed must fail.")
CFG_FLAG(window_proc_red, "window_proc_red", "dev", false, "VOTVCOOP_WINDOW_PROC_RED",
    "Developer red arm: never set. 1 makes game_window_proc never subclass the game window, so no message reaches the "
    "message filter: no hotkey, and no Escape for the native screens, which read it as a window message.")
CFG_FLAG(prop_act_mre_open_off, "prop_act_mre_open_off", "dev", false, "VOTVCOOP_PROP_ACT_MRE_OPEN_OFF",
    "Developer red arm: never set (HOST). 1 makes the host skip rolling the contents of an MRE a client opens or a first "
    "aid kit it unpacks, so the act drill's honest phase must FAIL at the mre step with \"the host processed the commit "
    "with no unpack: 0 unpacks on the host, 1 expected\".")
CFG_FLAG(food_state_poison_off, "food_state_poison_off", "dev", false, "VOTVCOOP_FOOD_STATE_POISON_OFF",
    "Developer red arm: never set (HOST). 1 sends every FoodState with no poison, so the act drill's mre step must FAIL "
    "on the client with \"no poisoned content reached this client\".")
// A drill seam, never on by default: the late-join drill sets it on the JOINER so that every seed landing before
// its spawn is held and replays at the bind, and every drill line that uses it names it. Not with
// bind_wait_selftest: its first check expects an unmarked eid to be refused.
CFG_FLAG(bind_wait_mark_unknown, "bind_wait_mark_unknown", "dev", false, "VOTVCOOP_BIND_WAIT_MARK_UNKNOWN",
    "Drill (the JOINER): the bind wait marks an eid this peer has no registry row for as deferred when a message "
    "for it arrives, so a seed that lands before its spawn is held and replays at the spawn's bind instead of "
    "being dropped as never bound. Pair with join_gate_red=1 on the host. Not with bind_wait_selftest, whose first check fails under it.")
CFG_INT(bind_wait_selftest, "bind_wait_selftest", "dev", 0, 0, 1, "VOTVCOOP_BIND_WAIT_SELFTEST",
    "Selftest (a CLIENT): once its world is announced, the bind wait's rules are checked on synthetic eids: a hold for "
    "an eid not deferred is refused, holds replay in order with the coalesced one in its place, a replay that holds "
    "again does not corrupt the pump, a given-up eid and a slot that left take their holds with them (also during a "
    "pump), a row awaiting its re-bind holds, the 65th hold of one eid is refused and counted, a module's Drop voids "
    "its stored, due and in-pass holds, and the per-kind tallies tell a coalesced hold from a distinct one and balance, a client slot has its own share of the pool. Its last check Clears the wait, ending the session's real marks. Prints [BIND-WAIT-SELFTEST] PASS or FAIL. With bind_wait_red=1 it prints RED ARM and no PASS.")
CFG_ENUM(prop_syncer_load_lane, "prop_syncer_load_lane", "dev", "transfer", "transfer|default", "VOTVCOOP_PROP_SYNCER_LOAD_LANE",
    "Drill knob (HOST): the lane the load arm's filler rides. transfer is the shipped lane of a payload that can "
    "exceed the blob ceiling; default puts the filler on the ordered lane the syncer's own messages ride, which is "
    "the red: a 4 MiB filler then stands ahead of the claim's answer and the grant misses its bound.")
CFG_INT(prop_syncer_load_kb, "prop_syncer_load_kb", "dev", 0, 0, 16384, "VOTVCOOP_PROP_SYNCER_LOAD_KB",
    "Drill (host and the kicking client, the same value; arm kick or forge): the filler the host queues on the transfer "
    "lane to the kicking client right before it says go, in KiB (0 = none). The client waits for the filler's first "
    "message before it claims, so its claim stands behind the transfer; its DONE line carries the grant latency and "
    "the filler counts.")
CFG_FLAG(drone_call_drill, "drone_call_drill", "dev", false, "VOTVCOOP_DRONE_CALL_DRILL",
    "Drill (BOTH peers): the client walks to the garage's drone console, opens its lid if it is shut, presses "
    "the leave-timer face twice (the click sounds on its copy and the host's stream flips the timer, then flips "
    "it back), then aims at the keyboard and presses it through the player's own E dispatch; each press goes to "
    "the host, which presses its console for the client. A sack the first press brought is followed by a "
    "second press, and the client's DONE line says whether the drone flew on its copy; the host logs its "
    "drone's changes. "
    "Lines tagged [DRONE-CALL-DRILL].")
CFG_FLAG(sat_console_solo_off, "sat_console_solo_off", "dev", false, "VOTVCOOP_SAT_CONSOLE_SOLO_OFF",
    "Developer red arm of the SAT console drill (solo, the host): never set. The host drains its consoles' lines only while a "
    "peer is connected, as before, so with no one joined its tw.check never shows and the drill must say FAIL.")
CFG_FLAG(sat_console_last_leave_off, "sat_console_last_leave_off", "dev", false, "VOTVCOOP_SAT_CONSOLE_LAST_LEAVE_OFF",
    "Developer red arm of the SAT console drill (rejoin, the host): never set. The last client's leave discards every "
    "console's terminal and forgets its lines, as the session's end does, so the returning client's sd.calall starts a "
    "run of its own and the drill must say FAIL.")
CFG_ENUM(sat_console_drill_life, "sat_console_drill_life", "dev", "1", "1|2", "VOTVCOOP_SAT_CONSOLE_DRILL_LIFE",
    "Which life of the SAT console drill's rejoining client this process is: the rig sets 2 when it restarts that client "
    "after the line '[SAT-DRILL] client: leaving mid-command'.")
CFG_STRING(sat_console_drill, "sat_console_drill", "dev", "", "VOTVCOOP_SAT_CONSOLE_DRILL", false,
    "Drill (BOTH peers): run -- a client types sd.cal, sauce.get and sv.hash at its SAT console; the host runs "
    "them on the terminal it keeps for that console and sends the lines back. rejoin -- the only client leaves in the "
    "middle of an sd.calall (run with --rejoin-marker and --rejoin-env VOTVCOOP_SAT_CONSOLE_DRILL_LIFE=2), the host's "
    "run goes on, and the client, back, is told its terminal is busy and gets the run's lines again (red: "
    "sat_console_last_leave_off=1 on the host). holds -- the host enters one SAT console and the client another: both must be held, then the client entering "
    "the host's console must be refused with the host's hold kept (red: sat_console_one_key=1 on both). conflict -- "
    "the host zeroes five dishes, the client types sd.calall at its console, and the host's own sd.calall at another "
    "console must be refused with the running console's name; conflict_red -- the client types a line that ends at "
    "once, so the host's must run and the drill must FAIL. solo (the host alone, no client) -- the host enters a console "
    "and types tw.check, which the lane must run and show on that console. Lines tagged [SAT-DRILL].")
CFG_FLAG(sat_console_one_key, "sat_console_one_key", "dev", false, "VOTVCOOP_SAT_CONSOLE_ONE_KEY",
    "Developer red arm: never set (BOTH peers). 1 makes every SAT console claim the one key \"sat\", as before each "
    "had its own, so the SAT console drill's holds arm must FAIL: the second console is refused.")
CFG_STRING(calib_drill, "calib_drill", "dev", "", "VOTVCOOP_CALIB_DRILL", false,
    "Drill (BOTH peers): the host holds four dishes at values no dish rests at. A client writes another value into "
    "its copy of the first, which the lane must put back within 3 s while the host's never takes it; writes it "
    "again and calls setPrec at once, whose average must be the host's; runs an uncalibrator's use on the second "
    "and a toolgun calibration tool's 2.5 on the third, which the host must perform and the client's copy hold, and "
    "the tool's NaN on the fourth, which the host must refuse and answer. "
    "run -- the host holds them once a client is in its world; join -- before any client connects. Lines tagged "
    "[CALIB-DRILL]; the client's DONE line ends it.")
CFG_STRING(camera_drill, "camera_drill", "dev", "", "VOTVCOOP_CAMERA_DRILL", false,
    "Drill (BOTH peers): does a picked-up camera stick to its wall again, and by whose hand. grab -- the host hangs "
    "a camera on a wall a walker reaches (before any client joins); the client finds it stuck, walks to it, grabs "
    "it, holds 3 s of world time, lets go and watches 2.5 s more; the prop-stick lines of both peers carry the "
    "cause. grab_near -- the same, the walk ending as close to the wall as the director allows. host_grab_near -- "
    "the host does the near grab on its own camera (the control; no client needed). Lines tagged [CAMERA-DRILL]; "
    "the grabber's DONE line ends it. The state arms, each ended by the client's \"[CAMERA-DRILL] <arm> PASS|FAIL\" "
    "line: host-toggle -- the host switches a camera on, the client reads it on; client-toggle -- the client's press "
    "is refused here and performed by the host; light -- the same for the laptop's camera-light button, after a walk "
    "to the laptop; host-event -- the host fires the gray event beside a switched-on camera, the client reads it on "
    "and then off; join -- the host switches both bits on before any client joins, every session reads both.")
CFG_STRING(sleepingbag_drill, "sleepingbag_drill", "dev", "", "VOTVCOOP_SLEEPINGBAG_DRILL", false,
    "Drill (BOTH peers): a sleeping bag unrolls and folds once on each peer, one for one. run -- once a client is "
    "in its world the host drops a packed bag on a floor a route reaches; the client walks to it, unrolls it, "
    "waits 5 s of world time to see its deployed form stand, and folds it; then the host unrolls and folds it "
    "itself and the client reads each change; last, the host drops a bunk mattress on another empty floor and the "
    "client takes it off. Each peer judges its own copy: the old form gone, exactly one new form with an element id. "
    "Lines tagged [BAG-DRILL]; the client's DONE line ends it.")
CFG_STRING(notebook_drill, "notebook_drill", "dev", "", "VOTVCOOP_NOTEBOOK_DRILL", false,
    "Drill (EVERY peer): a notebook's page is written at one peer's editor and read on the others. run -- once a "
    "client is in its world the host drops a notebook on a floor a route reaches and writes a seed page; the client "
    "walks to it, opens it with the notebook's own action and holds its claim; the host presses the open on its own "
    "copy, and the claim sends its editor out again; the client types a page and leaves the editor open, and the "
    "host reads it (the publish at the editor's commit) and checks that its rule refuses a slot that is not the holder; the client then "
    "writes a last page and closes with the editor's own quit, and the host's copy must read it, taken from the slot "
    "that still held the claim. A second client (the rig's "
    "--observer) reads the page too. rejoin -- the same, and the client's first life ends on \"client LIFE DONE\"; its "
    "second life reads the page from the snapshot. red -- the editor is closed with the game's discard (skipEdit), "
    "so no page is carried and the host's read must fail. Lines tagged [NOTE-DRILL]; each peer's DONE line ends it.")
CFG_STRING(laptop_tab_drill, "laptop_tab_drill", "dev", "", "VOTVCOOP_LAPTOP_TAB_DRILL", false,
    "Drill (BOTH peers): everyone sees the tab the base computer's user is on. The user walks to the PC with the "
    "director, enters it and switches tabs; the other peer judges the LAST tab on arrival of a state carrying it. tab "
    "-- the client holds, the host reads tab 10; tab-host -- the host holds, the client reads; tab-handover -- the "
    "client holds and leaves, the host enters on the shared tab and switches, the client reads it; tab-norc -- a "
    "viewer reads the cameras tab with its createRC run 0 times; tab-subgame -- the sub-game button's tab reaches the "
    "host; tab-range -- a holding client sends a raw index past the switcher's last, the host drops and counts it as "
    "a bad index; tab-forged -- a client holding nothing sends a report, the host drops and counts it as not the "
    "holder's; tab-slot -- the host hands the client a state stamped with another sender's slot, which it drops and "
    "counts as a bad slot; tab-join -- the host switches to tab 4 before any client connects, and every joiner reads "
    "it; tab-relay (needs --observer) -- the first client holds, the second reads, and the first is sent no state. "
    "Lines tagged [LAPTOP-TAB-DRILL]; the judging peer's PASS or FAIL line ends the arm.")
CFG_STRING(power_decay_drill, "power_decay_drill", "dev", "", "VOTVCOOP_POWER_DECAY_DRILL", false,
    "Drill (BOTH peers): the generators' 30 s decay tick. watch: each peer says every tick's verdict, a client "
    "refusing its own and the host running its own, and the client's second tick prints the DONE line; red: a "
    "client runs its own tick, the negative control. Lines tagged [POWER-DECAY].")
// The signal workstation's drills: their own file, one concept, included as _dev_swinger.inc is below.
#include "coop/config/config_registry_rows_dev_desk.inc"
CFG_STRING(toggle_drill, "toggle_drill", "dev", "", "VOTVCOOP_TOGGLE_DRILL", false,
    "Drill (BOTH peers), by kind: garage, tap (a faucet or a sink), locker or lid. The device of that kind "
    "with the lowest key in its lane, toggled through its own verb by the client and toggled back by "
    "the host whenever it crossed; each peer logs every change of its state. Lines tagged "
    "[TOGGLE-DRILL]; the client's DONE line ends it. One way: oven_host (the host repairs the oven once a client's world is ready, the "
    "client reads it; a client's own repair is an ask the host judges, drilled by oven_progress_drill=repair); the host puts "
    "back an oven its save had repaired before any client connects, and the reader's DONE line ends it.")
// The swinger drill's row: its own file, one concept, included as _dev_nb.inc is below.
#include "coop/config/config_registry_rows_dev_swinger.inc"
CFG_STRING(door_drill_door, "door_drill_door", "dev", "", "VOTVCOOP_DOOR_DRILL_DOOR", false,
    "With door_drill or door_drill_arm: the object name of the one door the walker walks to, or the dent arms hit (e.g. "
    "door_GEN_VARIABLE_door_C_CAT_45); empty walks the nearest one its navmesh reaches.")
CFG_FLAG(lookat_aim_drill, "lookat_aim_drill", "dev", false, "VOTVCOOP_LOOKAT_AIM_DRILL",
    "Drill (BOTH peers): walk to the nearest prop with the bot director, turn the camera onto it, "
    "and hold there without pressing anything, so the churn probe above has an aim to read. Says "
    "one readiness line once the game's own trace resolves the prop.")
// The diagnostic probes and censuses of the entity and prop seams: their own file, one concept, included as
// _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_probes.inc"
CFG_FLAG(force_chippile_unclaim, "force_chippile_unclaim", "dev", false, nullptr,
    "Test driver: force chip-pile unclaim paths.")
CFG_FLAG(disable_completeness_floor, "disable_completeness_floor", "dev", false, nullptr,
    "Test driver: disable the per-class completeness floor (join sweep).")
CFG_FLAG(keypad_probe, "keypad_probe", "dev", false, nullptr,
    "Diagnostic probe: keypad state.")
CFG_FLAG(keypad_synth, "keypad_synth", "dev", false, nullptr,
    "Test driver: synthesize keypad presses (disruptive).")
CFG_FLAG(save_identity_map_log, "save_identity_map_log", "dev", false, nullptr,
    "Diagnostic logging for the save-identity map.")
CFG_FLAG(save_identity_bind, "save_identity_bind", "dev", false, nullptr,
    "Diagnostic: save-identity bind instrumentation.")
CFG_FLAG(force_kerfur_unmap, "force_kerfur_unmap", "dev", false, nullptr,
    "Test driver: force kerfur identity unmap paths.")
CFG_FLAG(force_save_churn, "force_save_churn", "dev", false, nullptr,
    "Test driver: force save churn (identity stress).")

// The receive boundary's drills (admission forgery, the hostile-peer drill): their own file, one
// concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_boundary.inc"
CFG_FLAG(l10n_selftest_red, "l10n_selftest_red", "dev", false, "VOTVCOOP_L10N_SELFTEST_RED",
    "The l10n selftest's red arm: one expected plural form is made wrong, so the selftest says FAIL "
    "and the rig's verdict reads it. Changes nothing else.")
CFG_FLAG(l10n_sink_log, "l10n_sink_log", "dev", false, "VOTVCOOP_L10N_SINK_LOG",
    "Log each interface text a native screen or the feed drew that did not come through the catalogue "
    "(`l10n-sink: RAW ...`, once per distinct text). Reads only under ui.language=en_XA, where every looked-up "
    "line is wrapped in [[ ]]. Changes nothing else.")
// The native-UI probe, two knobs on purpose: the read half answers the questions the native
// server browser's design left unmeasured and touches nothing, while the write rung, the one
// that decides the screen's placement, writes into the live shipped widget switcher, and a
// write into the one hands-on-verified native inject does not ride the same opt-in as a log
// line.
CFG_FLAG(native_ui_probe, "native_ui_probe", "dev", false, "VOTVCOOP_NATIVE_UI_PROBE",
    "Diagnostic probe (READ-ONLY): UMG class/function resolution census, donor "
    "residency, the ui_menu switcher child map, and the count of frames presented "
    "while no world exists.")
CFG_ENUM(native_text_probe, "native_text_probe", "dev", "off", "off|ladder|look", "VOTVCOOP_NATIVE_TEXT_PROBE",
    "Diagnostic probe, and it WRITES. ladder: adds a UEditableTextBox to the live native "
    "browser panel once per rung, each time focused a different way (same tick, after "
    "layout, SetUserFocus, SetInputMode_UIOnlyEx, key-down, none), POSTS characters into "
    "the game window, reads the field's own Text back, and removes it. Answers which "
    "way, if any, lets Slate route keystrokes into a hand-wired widget tree. Asserts on "
    "the TEXT, never on HasKeyboardFocus, which was measured lying about a live field. "
    "look: names the parts of a text box's style, lists the game's own text boxes, and "
    "holds three fields on the panel for a screenshot (an unstyled box, one styled from "
    "a game box, our native text field), then removes them.")
CFG_FLAG(native_click_probe, "native_click_probe", "dev", false, "VOTVCOOP_NATIVE_CLICK_PROBE",
    "Diagnostic probe, and it WRITES: adds a Button and an EditableTextBox to the live "
    "native browser panel, one at a time, clicks them by posted mouse messages (the OS "
    "cursor is untouched) and removes them. Reads whether a delegate bound to our button "
    "catches 5 of 5 clicks (and 0 with no bind), and whether the click alone focuses the "
    "box so posted characters land in it. Its last arm, aim, moves a small button over "
    "nine places of the window and counts the clicks that land at the drills' own aim "
    "and at two points computed from the viewport.")
CFG_FLAG(drill_cursor, "drill_cursor", "dev", false, "VOTVCOOP_DRILL_CURSOR",
    "Test instrument: while a drill holds its posted-mouse pointer, the game's cursor "
    "reads (user32 GetCursorPos) answer that point instead of the OS cursor, so Slate "
    "hovers and completes a click on a posted press and release. The real cursor is "
    "never moved. Needed by native_click_probe's OnClicked count and any drill that "
    "clicks a real button.")
CFG_FLAG(native_ui_probe_write, "native_ui_probe_write", "dev", false,
    "VOTVCOOP_NATIVE_UI_PROBE_WRITE",
    "RUNG 1 of native_ui_probe, and it WRITES: adds a throwaway UUserWidget to the "
    "live ui_menu widget switcher, shows it for ~2 s, then restores the previous "
    "active index and removes it. Main menu only, never with a session up. Requires "
    "native_ui_probe=1.")
CFG_FLAG(browser_autoopen, "browser_autoopen", "dev", false, "VOTVCOOP_BROWSER_AUTOOPEN",
    "Show the native browser as soon as it is built, without a click -- an autonomous "
    "run cannot press the Join a game button.")
CFG_FLAG(browser_selftest, "browser_selftest", "dev", false, "VOTVCOOP_BROWSER_SELFTEST",
    "Drill (solo, at the main menu, browser_autoopen and drill_cursor on): the native browser checks itself once it is "
    "shown -- scroll, tabs, table, rows, keys, Back -- with posted window messages.")
CFG_ENUM(browser_state_drill, "browser_state_drill", "dev", "off", "off|green|red_prior|red_block|red_hold|red_hide|red_bound",
    "VOTVCOOP_BROWSER_STATE_DRILL",
    "Drill (solo, at the main menu, browser_autoopen off): opens the native browser, then "
    "judges that a first Show with no page to return to does not open, that the game reports the Join a game "
    "button HitTestInvisible while it shows, that one failed read "
    "of the switcher's active index leaves it shown, that a real move to another page still closes it, that a "
    "Hide whose own read fails holds and then restores the page, and that reads failing for good make it give "
    "its latch up, at the tick and at a held Hide (one ERROR line each). 'green' expects PASS. 'red_prior', "
    "'red_block', 'red_hold', 'red_hide' and 'red_bound' "
    "(developer red arms, never set) switch off one fix each; each expects FAIL on its own leg. "
    "'rig: VERDICT browser-state'. Writes the switcher index.")
CFG_ENUM(connwords_drill, "connwords_drill", "dev", "off", "off|green|list|red_pane|red_list", "VOTVCOOP_CONNWORDS_DRILL",
    "Drill of the connection words. 'green' (solo, at the main menu, drill_cursor on, browser_autoopen off, "
    "net.master_custom at tools/fake_master.py --conn-mix, an English interface): finds one shown row each of a NAT traversal "
    "game with nobody in, a port forwarding game and a NAT traversal game with link counts, by the rows' data, reads each row's "
    "link cell, presses it with posted mouse messages and reads the details pane's two lines, judging that a NAT traversal game "
    "shows no mark and no counts, a port forwarding game shows Hosted with: Port forwarding (UDP), and the counted game says "
    "what the host counted. "
    "'rig: VERDICT connwords'. 'red_pane' (developer red arm, never set) takes the pane's mode word from the link counts "
    "instead of the host's own mode and expects FAIL at the open-port row's pane. 'list' (two peers, on the host) judges the "
    "five words of the Players page and, after peer-world-ready, that the client's measured link reads Local network: "
    "'rig: VERDICT connwords-list'. 'red_list' (developer red arm, never set) makes the Players page's Local network word read "
    "the old raw LAN and expects FAIL at the first word check. Writes nothing.")
CFG_ENUM(script_gate_drill, "script_gate_drill", "dev", "off", "off|on|settle", "VOTVCOOP_RUN_SCRIPT_GATE_DRILL",
    "Drill (solo or host). on: the script-body gate refuses Blueprint verbs per call on one of two signal "
    "servers on every dispatch route, reads an out parameter through the frame, and watches two classes' "
    "ReceiveTick by class and name beside an unscoped control. MUTATES the two servers' break state, "
    "restored after. settle: a name watch is settled when WatchName returns, on a prop class this process has not "
    "loaded; says 'rig: VERDICT scriptgate-settle PASS|FAIL|INVALID': (a) the watch is live at the call, (b) a misspelled "
    "function of that class is judged dead by the gate's judge task when the drill loads the class, decided at the judge's "
    "answer, (c) two threads registering one row leave one record and both are told live, decided at their join. INVALID "
    "when the world never readies, every candidate class is loaded already, the class does not load, or the judge never "
    "answers.")
CFG_FLAG(script_gate_settle_red, "script_gate_settle_red", "dev", false, "VOTVCOOP_SCRIPT_GATE_SETTLE_RED",
    "Developer red arm of script_gate_drill=settle: never set. The function (b) misspells is spelled correctly, so the judge "
    "task answers live for it, and the drill says 'rig: VERDICT scriptgate-settle FAIL' at that answer.")
CFG_FLAG(class_lifetime_probe, "class_lifetime_probe", "dev", false, "VOTVCOOP_CLASS_LIFETIME_PROBE",
    "Probe: once per world, the menu's included, and every 30 s within one, every loaded Blueprint and "
    "native class judged against the identity it had when last seen (the same object, the same address "
    "holding a new one, a new address, or gone), with the functions its watched rows name judged the "
    "same way. Read-only but for the slot serials it assigns.")
CFG_FLAG(class_resolve_drill, "class_resolve_drill", "dev", false, "VOTVCOOP_CLASS_RESOLVE_DRILL",
    "Drill, the class resolver; set on BOTH peers. The client names prop Blueprint classes its object index "
    "does not hold (from the engine's asset registry); the host loads and spawns three of them, and the client "
    "must load each class on the host's word and hold a bound mirror of every one. The host prints 'rig: VERDICT "
    "class-resolve PASS|FAIL|INVALID' (INVALID when the client holds every prop class, or the host cannot spawn "
    "three) and 'class-resolve: DONE on host'. It MUTATES the world (three props on the host). Run it on a fresh "
    "client: residency varies by run.")
CFG_FLAG(class_resolve_lookup_only, "class_resolve_lookup_only", "dev", false, "VOTVCOOP_CLASS_RESOLVE_LOOKUP_ONLY",
    "Developer red arm of the class-resolve drill: never set. On the CLIENT, the resolver's registry step is off, so "
    "a class the client has not loaded is not loaded and the host's spawn of it is dropped, as before the resolver; "
    "the host's verdict is FAIL.")
// The sibling row files that follow (the prop key index probes on): config_registry_rows_dev_siblings.inc.
#include "coop/config/config_registry_rows_dev_siblings.inc"
