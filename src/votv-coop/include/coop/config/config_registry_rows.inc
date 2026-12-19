// coop/config/config_registry_rows.inc -- the one registry row list, X-macro'd: config_registry.h expands it into
// the typed handle declarations and the font-role defaults, and config_registry.cpp expands it seven times (index
// enum, row table, font-role row indices, row flags, row labels, handle definitions, font-role handle array), so
// every artifact comes from one list with no transcription. The entry forms (ident is the C++ handle name, key
// the canonical ini spelling, desc the catalog's human text, semantics only, since the allowed tokens, ranges and
// env twin are generator-emitted from the columns): CFG_FLAG (ident, key, section, default, envVar, desc);
// CFG_INT and CFG_FLOAT add a range; CFG_ENUM takes the token list, an empty default being the unset sentinel
// allowed only for the role and ICE rows; CFG_STRING adds the seeded flag; CFG_IDENTITY is minted with no
// default; CFG_FONTROLE takes the role suffix and the default family index. A default is either the value the
// code used before the registry or an alias of the one owning constant. CFG_ROWFLAGS(ident, flags) marks the row
// `ident` with RowFlag bits, by convention directly under it, as Source declares FCVAR_REPLICATED with the cvar
// (config_registry.h). CFG_LABEL(ident, "text") gives the row `ident` a plain-English name for a generated pane
// (a row without one is never drawn); directly under the row, beside its CFG_ROWFLAGS.

// The [net] section.
CFG_STRING(net_nick, "net.nick", "net", kMyNameDefault, "VOTVCOOP_NET_NICK", true,
    "Your display name, shown to other players (nameplates, chat, the scoreboard).")
// Client scope: this player's own say over the server list showing their name. It is sent in the Join, so a change
// applies from the next join (never mid-session), and the host's net.list_names still applies on top of it.
CFG_FLAG(net_show_my_name, "net.show_my_name", "net", true, "VOTVCOOP_NET_SHOW_MY_NAME",
    L10N_MARK("Whether the server list shows your name beside the server you are in, and whether a name search can "
    "find it. The server's own setting still applies: your name shows only when both allow it. It is sent when you "
    "join, so a change applies from your next join."))
CFG_LABEL(net_show_my_name, L10N_MARK("Show my name in server lists and search"))
// The lobby password, remembered between sessions so a host who has told friends one value
// need not tell them a new one every time. Written by the hosting window, which mints one the
// moment the player chooses a password and leaves it editable. It has an env twin: an env var
// is visible to every process on the box, but so is the ini line, so excluding it would buy
// nothing against an attacker already running as this user, and it would leave an untestable
// lane, since the drill that proves a wrong password is refused has no other way to configure
// the two peers. Not seeded: a generated value written at first boot would mint a password
// for every player who never hosts, and a value nothing produced is what gets pasted into a
// bug report.
CFG_STRING(net_lobby_password, "net.lobby_password", "net", "", "VOTVCOOP_NET_LOBBY_PASSWORD",
    false,
    "Password for sessions you host with the lock on. Generated for you when you first turn "
    "the lock on; change it to anything you like. Only players you give it to can join.")
// The password offered when joining someone else's locked session, a different secret from
// the one above; separating them closed a real leak. As one row, the join fell back to the
// lobby password when no prompt had been filled in, and that row holds the password the
// player's own hosted sessions require, so a player who had ever hosted a locked lobby offered
// their own secret to any locked host reached on the direct, LAN or scripted lanes; the
// binding gate stops a stranger grinding it, but carrying the wrong secret to the right host
// is not what binding covers. Normal play never touches this: the browser's prompt supplies
// the value for the one join it was typed for and clears it on use. The row exists for the
// client with no prompt: a scripted, LAN or dedicated joiner.
CFG_STRING(net_join_password, "net.join_password", "net", "", "VOTVCOOP_NET_JOIN_PASSWORD",
    false,
    "Password to offer when you join a locked server, for setups with no UI to type it in. "
    "Leave empty -- the server browser asks you when you click Connect on a locked server.")
CFG_FLAG(net_lobby_locked, "net.lobby_locked", "net", false, "VOTVCOOP_NET_LOBBY_LOCKED",
    "Whether the sessions you host require the password above. Set from the hosting window; "
    "remembered so your next session starts the way your last one did.")
CFG_ENUM(net_role, "net.role", "net", "", "host|client", "VOTVCOOP_NET_ROLE",
    "Auto-start role for the LAN test framework. Leave unset for normal play -- the in-game "
    "Multiplayer menu handles hosting and joining.")
CFG_STRING(net_peer, "net.peer", "net", "127.0.0.1", "VOTVCOOP_NET_PEER", false,
    "Test framework: the host address a client connects to at auto-start (lan topology).")
CFG_ROWFLAGS(net_peer, kRowAddress)
CFG_STRING(net_server, "net.server", "net", "", "VOTVCOOP_NET_SERVER", false,
    "The server this install hosts: the name of its folder under multivoid_servers in the mod's folder. "
    "Set from your nickname the first time you host; empty means you have not hosted yet.")
CFG_INT(net_port, "net.port", "net", ::coop::net::kDefaultPort, 1, 65535, "VOTVCOOP_NET_PORT",
    "UDP port a DIRECT host listens on: the lan topology, and a DIRECT game hosted from the menu.")
CFG_ENUM(net_topology, "net.topology", "net", "lan", "lan|p2p", "VOTVCOOP_NET_TOPOLOGY",
    "Transport shape: lan = direct UDP, p2p = internet session via the signaling server "
    "(NAT traversal, no port forwarding needed).")
CFG_INT(net_sendbuf_kb, "net.sendbuf_kb", "net", 0, 0, 262144, "VOTVCOOP_NET_SENDBUF_KB",
    "Per-connection network send buffer, KB. 0 = the mod's default. Testing knob -- lowering "
    "it forces send-buffer backpressure (the delivery-queue drill).")
CFG_INT(net_sendrate_kbs, "net.sendrate_kbs", "net", 0, 0, 1048576, "VOTVCOOP_NET_SENDRATE_KBS",
    "Fixed network send rate, KB/s (sets the transport's min+max rate clamp). 0 = the mod's "
    "default. Testing knob -- lowering it simulates a slow link end-to-end.")
CFG_FLAG(net_ratecontrol, "net.ratecontrol", "net", true, "VOTVCOOP_NET_RATECONTROL",
    "Whether the mod paces each connection at a rate it MEASURES. On by default, and the only "
    "thing that writes a send rate: nothing is pinned globally any more. Turning it OFF is a "
    "drill's control arm, not a fallback to the old behaviour -- with no writer at all the "
    "transport runs every link at its own stock 256 KB/s for the session's life. "
    "net.sendrate_kbs above overrides both.")
CFG_INT(net_fakelink_kbs, "net.fakelink_kbs", "net", 0, 0, 1048576, "VOTVCOOP_NET_FAKELINK_KBS",
    "Simulated OUTBOUND link capacity, KB/s (GNS FakeRateLimit_Send: a process-global policer "
    "that silently DROPS packets beyond the budget -- worst-case thin-uplink physics). 0 = off. "
    "Testing knob for the overdrive drill; pair with net.sendrate_kbs above this value.")
CFG_INT(net_fakelag_ms, "net.fakelag_ms", "net", 0, 0, 2000, "VOTVCOOP_NET_FAKELAG_MS",
    "Simulated extra one-way delay on every OUTBOUND packet, ms (GNS FakePacketLag_Send, "
    "process-global), so the round trip grows by this much when both peers set it. 0 = off. "
    "Testing knob for the send-rate law on a long link.")
CFG_FLAG(net_rate_base_off, "net.rate_base_off", "net", false, "VOTVCOOP_NET_RATE_BASE_OFF",
    "Drill knob, the no-probe condition (not a red): the send-rate law admits no probe to a link's base round trip, as on "
    "a link busy from its first second (a joiner's world stream), so every join takes the ping-floor base. "
    "Pair with net.fakelag_ms for a long link.")
CFG_INT(net_fakeloss_send_pct, "net.fakeloss_send_pct", "net", 0, 0, 100,
    "VOTVCOOP_NET_FAKELOSS_SEND_PCT",
    "Percent of OUTBOUND packets silently discarded (GNS FakePacketLoss_Send, process-global). "
    "0 = off. Testing knob for the send-rate law on a lossy link.")
CFG_INT(net_fakeloss_recv_pct, "net.fakeloss_recv_pct", "net", 0, 0, 100,
    "VOTVCOOP_NET_FAKELOSS_RECV_PCT",
    "Percent of RECEIVED packets silently discarded (GNS FakePacketLoss_Recv, process-global). "
    "0 = off. Testing knob for the send-rate law on a lossy link.")
CFG_INT(net_fakejitter_ms, "net.fakejitter_ms", "net", 0, 0, 1000, "VOTVCOOP_NET_FAKEJITTER_MS",
    "Mean extra random delay on every OUTBOUND packet, ms (GNS FakePacketJitter_Send_Avg, "
    "exponentially distributed, applied to every packet; packets are clumped, not reordered). "
    "0 = off. Testing knob for the send-rate law on a link whose round trip wanders.")
CFG_STRING(net_fakelink_steps, "net.fakelink_steps", "net", "", "VOTVCOOP_NET_FAKELINK_STEPS", false,
    "Changes the fake-link knobs above DURING a run, timed from the world transfer's own events: "
    "steps separated by ';', each <origin>+<seconds>:<key>=<value>[&<key>=<value>] (keys join "
    "with '&', because the rig's --config splits on commas). Origin: begin "
    "(the world blob's announce -- the joiner's Begin, the host's first chunk) or wr (the "
    "joiner's world-ready -- its announce, the host's receipt of it). Keys: lag, jitter, "
    "loss_send, loss_recv, kbs (net.fakelink_kbs). Example: begin+3:lag=150&loss_send=2;wr+0:lag=0. "
    "A schedule that does not parse is ignored whole. Every session start first returns all five "
    "knobs to their own rows' values. Empty = none. Testing knob.")
CFG_INT(net_fakereorder_pct, "net.fakereorder_pct", "net", 0, 0, 100, "VOTVCOOP_NET_FAKEREORDER_PCT",
    "Percent of RECEIVED packets held back by net.fakereorder_ms (GNS FakePacketReorder_Recv, "
    "process-global), so the packets behind them arrive first: a reordering link, which a LAN "
    "never is. 0 = off. Testing knob for the newest-wins stream stores.")
CFG_INT(net_fakereorder_ms, "net.fakereorder_ms", "net", 50, 1, 1000, "VOTVCOOP_NET_FAKEREORDER_MS",
    "How long net.fakereorder_pct holds a received packet back, ms (GNS FakePacketReorder_Time).")
// The official master is compiled in (protocol.h kOfficialMaster); this row is a second master the
// player runs themselves, the browser's Custom tab. Empty = none set. Read once at start.
CFG_STRING(net_master_custom, "net.master_custom", "net", "", "VOTVCOOP_NET_MASTER_CUSTOM", false,
    "Your own master server's address (host:port, TLS; http:// for a cleartext test). Adds a Custom "
    "tab to the server browser. Read at launch: a change applies after a restart.")
CFG_ROWFLAGS(net_master_custom, kRowAddress)
CFG_STRING(net_master, "net.master", "net", "", nullptr, false,
    "Which master the server browser lists and where a game you host is listed: Public or "
    "Custom. Written when you pick a tab in the browser; empty means Public.")
CFG_STRING(net_signaling, "net.signaling", "net", "", "VOTVCOOP_NET_SIGNALING", false,
    "Signaling (rendezvous) server for a P2P connection made WITHOUT a master (a test, or a "
    "host's gen: line). Empty means the chosen master's own. Games found in the server browser "
    "always use the one their master hands out.")
CFG_ROWFLAGS(net_signaling, kRowAddress)
CFG_STRING(net_signaling_token, "net.signaling_token", "net", "", "VOTVCOOP_NET_SIGNALING_TOKEN", false,
    "Access token for a self-hosted signaling server. The official flow mints per-session "
    "tokens automatically -- leave empty.")
// The host identity's job doubled and the description followed. It was a routing value read
// on the internet branch alone, which host to rendezvous with over signaling; it is now also
// the anchor a joiner binds the answering key to, and the password proof refuses to be
// emitted without that binding, so it is read on the direct and LAN lanes too. A player given
// only an address is unbound: they can still join any open server and are refused by a
// locked one with a sentence saying why. A stale value here refuses every direct and LAN
// join, hence the sharper clear-it in the text.
CFG_STRING(net_host_identity, "net.host_identity", "net", "", "VOTVCOOP_NET_HOST_IDENTITY", false,
    "The host you expect to reach, as their `gen:` line -- needed only to join a "
    "PASSWORD-LOCKED server by direct address or on a LAN, where nothing else can tell you "
    "who is answering. Leave it empty otherwise, and CLEAR it when you stop using it: a "
    "leftover value makes every direct connection refuse, because the host that answers is "
    "not the one it names. Joining from the server browser never needs it.")
CFG_STRING(net_stun, "net.stun", "net", "stun.l.google.com:19302", "VOTVCOOP_NET_STUN", false,
    "STUN server list for NAT discovery (host:port, comma-separated).")
CFG_ROWFLAGS(net_stun, kRowAddress)
CFG_STRING(net_turn, "net.turn", "net", "", "VOTVCOOP_NET_TURN", false,
    "Static TURN relay server list. Empty = none; the master mints ephemeral TURN "
    "credentials when a session needs a relay.")
CFG_ROWFLAGS(net_turn, kRowAddress)
CFG_STRING(net_turn_user, "net.turn_user", "net", "", "VOTVCOOP_NET_TURN_USER", false,
    "Static TURN username (dev / self-hosted relays only).")
CFG_STRING(net_turn_pass, "net.turn_pass", "net", "", "VOTVCOOP_NET_TURN_PASS", false,
    "Static TURN password (dev / self-hosted relays only).")
CFG_ENUM_FAILCLOSED(net_ice, "net.ice", "net", "all", "all|relay", "VOTVCOOP_NET_ICE",
    "What other players see of your address. all = every path, direct first; relay = only "
    "through a TURN relay (the lobby master's, or net.turn), so peers see the relay's address "
    "instead of yours, and joining a direct lobby or by address is refused, since that would "
    "show the host yours (hosting DIRECT still publishes your address). Any other value, or a "
    "multivoid.ini that cannot be read, refuses automatic sessions and every direct join until "
    "it is fixed.")

// The receive-boundary novelty cap (coop/text/novelty_ledger.h). Every codepoint in the
// repertoire is rasterisable on demand from chat text, the one attacker-controlled string in
// the process, so a few hundred bytes of diverse UTF-8 can force thousands of rasterisations
// on every receiving peer inside one frame. These bound the burst, not the total (the ledger
// is monotone by design); pack exhaustion is answered by capacity, in the fonts module. Filed
// under [net] because what they police is an inbound peer field: the refusal happens beside
// the strict UTF-8 decode, not at any draw call.
CFG_INT(net_novelty_budget, "net.novelty_budget", "net", 512, 0, 100000, nullptr,
    "Never-before-seen codepoints one peer may introduce per window (0 = no cap). "
    "A text field that would exceed it is refused whole.")
CFG_INT(net_novelty_window_ms, "net.novelty_window_ms", "net", 10000, 100, 3600000, nullptr,
    "Length of the novelty budget window, in milliseconds.")
// The host's connection cap at the accept edge (coop/net/connect_history): MTA's join-flood window,
// thirty seconds per address and then thirty seconds of refusal, but not its four (CGame.cpp:163): an
// MTA address is one player, while a LAN party or a NAT puts a whole lobby behind one address, so a
// full session of sixteen opens fifteen connections inside one window. The default is the most the
// history keeps per address (kMaxStamps, 16), which is the player ceiling. Filed under [net] because
// it is a host policy on inbound connections; the refusal carries MV-H29.
CFG_INT(net_connect_cap, "net.connect_cap", "net", 16, 0,
    ::coop::net::connect_history::History::kMaxStamps, "VOTVCOOP_NET_CONNECT_CAP",
    "Host: connections one address may open per window before it is refused for one window "
    "(0 = no cap). On the internet lane no address is known when a connection arrives, so it "
    "is counted at its identity proof, by the address its route reports or by the identity it "
    "proves over a relay. A refused joiner sees code MV-H29.")
CFG_INT(net_connect_window_s, "net.connect_window_s", "net", 30, 1, 3600,
    "VOTVCOOP_NET_CONNECT_WINDOW_S",
    "Host: length of the connection-cap window, in seconds; the refusal lasts as long.")
// The host's bound on the messages each client sends (coop/net/receive_budget.h): a token bucket per seated client
// over every packet it sends but its streams, which have buckets of their own. The numbers sit far above what a
// client of this build sends (its tickers and pollers allow a few hundred a second together; measured runs peaked
// at 21) and below the rates that cost the host. Filed under [net] as a host policy on inbound traffic; a client
// past it is closed with MV-H32.
CFG_INT(net_reliable_burst, "net.reliable_burst", "net", 65536, 1024, 1048576, nullptr,
    "Host: messages one client may send at once before the rate below applies.")
CFG_INT(net_reliable_rate, "net.reliable_rate", "net", 8000, 0, 1000000, nullptr,
    "Host: messages a second one client may send over time (0 = no bound). A client past both is "
    "disconnected with code MV-H32.")

// The [player] section.
CFG_IDENTITY(player_skin, "player_skin", "player",
    "Persisted body-skin choice, rolled from the starter list on first launch. Change it "
    "in-game (the game's Settings screen, under Profile).")
CFG_FLAG(nameplate, "nameplate", "player", true, nullptr,
    "Show my name above my head. Off: other players no longer see the floating name and health bar over your "
    "head, including players who join later (also a row in the game's Settings screen, under Profile).")
CFG_STRING(nick_color, "nick_color", "player", "unset", nullptr, false,
    "Your nickname color as RRGGBB hex, or unset. Pick it in-game (the game's Settings screen, under Profile).")

// The [ui] section. The scale range is the user-preference clamp; the scale module consumes
// this row's range and default, a single source.
CFG_FLOAT(ui_scale, "ui.scale", "ui", 1.25f, 0.75, 1.75, "VOTVCOOP_UI_SCALE",
    "Scale multiplier for the mod's UI panels.")
CFG_FLAG(ui_netstats, "ui.netstats", "ui", false, nullptr,
    "Show the network statistics overlay.")
CFG_FLAG(ui_chat_peer_actions, "ui.chat.peer_actions", "ui", true, nullptr,
    "Show peer action lines (joins, pickups, device use) in the chat feed.")
CFG_FLAG(ui_chat_skin_changes, "ui.chat.skin_changes", "ui", true, nullptr,
    "Show a chat line when another player changes their skin. This player's own view; the host's "
    "chat.skin_changes turns the lines off for everyone.")
CFG_STRING(ui_language, "ui.language", "ui", "auto", "VOTVCOOP_UI_LANGUAGE", false,
    "The language of the mod's own interface: auto follows the Windows display language, or name "
    "a locale such as zh_CN. A language without a catalogue shows English. Takes effect at the "
    "next start.")
CFG_STRING(browser_lastdirect, "browser.lastdirect", "ui", ::coop::net::kDefaultDirectAddr, nullptr, false,
    "The last address typed into the server browser's direct-connect box (remembered "
    "automatically). Its default names the port a host actually listens on (net.port), "
    "not Unreal's 7777, which nothing in the mod has ever bound. Replacing the address "
    "while keeping the port is the natural edit.")
CFG_ROWFLAGS(browser_lastdirect, kRowAddress)
CFG_FLAG(browser_include_no_guests, "browser.include.no_guests", "ui", true, nullptr,
    "Show servers with nobody in them but the host in the server browser (remembered automatically from the checkbox on "
    "that screen).")
CFG_FLAG(browser_include_full, "browser.include.full", "ui", true, nullptr,
    "Show servers that have no seat left in the server browser (remembered automatically from the checkbox on that screen).")
CFG_FLAG(browser_include_locked, "browser.include.locked", "ui", true, nullptr,
    "Show servers that ask for a password in the server browser (remembered automatically from the checkbox on that "
    "screen).")
CFG_FLAG(browser_include_other_versions, "browser.include.other_versions", "ui", false, nullptr,
    "Show servers you could not join, a different game version or mod build, in the server browser (remembered "
    "automatically from the checkbox on that screen).")
CFG_FLAG(multiplayer_menu_off, "multiplayer_menu_off", "ui", false, nullptr,
    "Set to 1 to hide the Multiplayer main-menu button (the mod stays loaded).")
CFG_STRING(game_build_ack, "game_build_ack", "ui", "", nullptr, false,
    "The game build the version popup was last answered for, written by its 'Continue anyway': the popup "
    "is asked once per game build, not per launch. Empty: never answered.")
CFG_STRING(ui_event_binds, "ui.event_binds", "ui", "", nullptr, false,
    "The keys bound to events in the Events cheat pane, written by its Bind buttons: name=vk or name=mods:vk items "
    "separated by commas (mods 1 Ctrl, 2 Shift, 4 Alt; vk a Windows key code). Read with bounds: a value past 8192 "
    "characters, an item past 96, an unknown event, F1, a bare modifier, or a key two events claim is ignored, and a key "
    "the game binds itself or one of Multivoid's own (the menu, player list, chat, voice panel and voice keys) is "
    "removed. Empty: no event is bound.")
// The composed font family, per-role enum rows. The default family per role: the menus, chat
// and the toast use fixedsys, the net overlay uses roboto; the family index
// order is the font family token list.
CFG_FONTROLE(ui_font_menu, "ui.font.menu", "menu", 3,
    "Font family for the mod's menus and panels.")
CFG_FONTROLE(ui_font_chat, "ui.font.chat", "chat", 3,
    "Font family for the chat feed.")
CFG_FONTROLE(ui_font_net, "ui.font.net", "net", 1,
    "Font family for the net-stats overlay.")
CFG_FONTROLE(ui_font_toast, "ui.font.toast", "toast", 3,
    "Font family for the update/version toast.")

// The [voice] section.
CFG_FLAG(voice_enabled, "voice.enabled", "voice", true, "VOTVCOOP_VOICE_ENABLED",
    "Master switch for voice chat (restart the game after changing).")
CFG_ENUM(voice_mode, "voice.mode", "voice", "ptt", "ptt|activation", "VOTVCOOP_VOICE_MODE",
    "Voice transmit mode: ptt = push-to-talk, activation = voice-activated.")
CFG_STRING(voice_ptt_key, "voice.ptt_key", "voice", "G", nullptr, false,
    "Push-to-talk key: a single letter, or a virtual-key number.")
CFG_STRING(voice_radio_ptt_key, "voice.radio_ptt_key", "voice", "H", nullptr, false,
    "Radio key: hold to talk to every player at once, at any distance, over static. Empty = disabled.")
CFG_STRING(voice_whisper_key, "voice.whisper_key", "voice", "", nullptr, false,
    "Whisper key (reduced voice range while held). Empty = disabled.")
CFG_STRING(voice_mute_key, "voice.mute_key", "voice", "", nullptr, false,
    "Microphone mute toggle key. Empty = disabled.")
CFG_FLOAT(voice_threshold_db, "voice.threshold_db", "voice", -50.0f, -120, 20, "VOTVCOOP_VOICE_THRESHOLD_DB",
    "Voice-activation threshold in dB: speech louder than this transmits (activation mode).")
CFG_FLOAT(voice_mic_gain_db, "voice.mic_gain_db", "voice", 0.0f, -60, 60, nullptr,
    "Microphone gain in dB applied before sending.")
CFG_STRING(voice_mic_device, "voice.mic_device", "voice", "", nullptr, false,
    "Capture device name; empty = system default. Pick it in the game's Settings screen, under Voice chat.")
CFG_STRING(voice_output_device, "voice.output_device", "voice", "", nullptr, false,
    "Playback device name; empty = system default. Pick it in the game's Settings screen, under Voice chat.")
CFG_FLOAT(voice_volume, "voice.volume", "voice", 1.0f, 0, 10, nullptr,
    "Master playback volume multiplier for incoming voice.")
CFG_FLOAT(voice_distance_cm, "voice.distance_cm", "voice", 4800.0f, 0, 1000000, nullptr,
    L10N_MARK("Maximum voice audibility distance in centimeters (4800 = 48 m); 0 = unlimited (a whisper "
    "stays local); the host's setting in a session. A value of 1..99 is a near-mute range, the "
    "host's to choose."))
CFG_ROWFLAGS(voice_distance_cm, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_distance_cm, L10N_MARK("Voice range"))
CFG_FLAG(chat_skin_changes, "chat.skin_changes", "ui", true, nullptr,
    L10N_MARK("Show every player a chat line when someone changes their skin. Off, nobody in this session sees "
    "them, whatever their own setting."))
CFG_ROWFLAGS(chat_skin_changes, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(chat_skin_changes, L10N_MARK("Skin change messages"))
CFG_FLAG(net_allow_other_builds, "net.allow_other_builds", "net", false, "VOTVCOOP_NET_ALLOW_OTHER_BUILDS",
    L10N_MARK("Let players whose Multivoid build differs from this server's join -- an unofficial build when this server runs "
    "the official one, the official build when this server runs a modified one. Applies to the next joins; players "
    "already in stay."))
CFG_ROWFLAGS(net_allow_other_builds, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(net_allow_other_builds, L10N_MARK("Allow other builds"))
CFG_ENUM(net_max_players, "net.max_players", "net", "2", "2|4|8|16", "VOTVCOOP_NET_MAX_PLAYERS",
    L10N_MARK("How many players this server seats, you included. Applies to the next joins; players already in "
    "stay, and a lower number never removes anyone."))
// Server-scope and live, but not replicated: nothing in a session reads the limit on a client (the browser
// gets it from the master, and the host's admission reads it), so no row is sent. MTA tells its joined clients
// the new maximum (CStaticFunctionDefinitions.cpp:10483); replicate this row when a client-side reader exists.
CFG_ROWFLAGS(net_max_players, kRowServer | kRowLive)
CFG_LABEL(net_max_players, L10N_MARK("Player limit"))
// The two rows the host tells the master (coop/net/announce_facts): server-scope and live, not replicated, since
// nothing in a session reads either on a client; the browser gets both from the master.
CFG_FLAG(net_list_names, "net.list_names", "net", true, "VOTVCOOP_NET_LIST_NAMES",
    L10N_MARK("Whether the server list shows who is playing on this server, and a name search can find them. Off, nobody "
    "can see the players' names from the list; a password-locked server never shows them. Each player's own setting "
    "applies as well, so a player may keep their name out. Takes effect within seconds."))
CFG_ROWFLAGS(net_list_names, kRowServer | kRowLive)
CFG_LABEL(net_list_names, L10N_MARK("Show player names in the server list and search"))
CFG_STRING(net_description, "net.description", "net", "", "VOTVCOOP_NET_DESCRIPTION", false,
    L10N_MARK("A few words about this server, shown to people who pick it in the server list: up to 240 bytes, longer "
    "text is cut. A change reaches the list within a minute."))
CFG_ROWFLAGS(net_description, kRowServer | kRowLive)
CFG_LABEL(net_description, L10N_MARK("Server description"))
CFG_FLAG(world_backrooms, "world.backrooms", "world", true, nullptr,
    L10N_MARK("Let a player's clip through the world take them to the backrooms and the game's two secret maps, each "
    "player alone. Off, the clip does nothing for anyone in the session, and a player already there stays until "
    "their visit ends."))
CFG_ROWFLAGS(world_backrooms, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_backrooms, L10N_MARK("Allow the backrooms"))
CFG_STRING(world_holidays, "world.holidays", "world", "auto", "VOTVCOOP_HOLIDAYS", false,
    "The holidays this server's world is in, for every player: auto (the host's own date decides, as in single player), none, "
    "or a comma-separated set of halloween, christmas, easter and april1st. A player who joins takes the host's set for "
    "the world's holiday decorations, the witch broom, the winter and the ATV's April Fools look, whatever the date on their own "
    "machine. Things the host's world decided when it loaded keep the date-based holidays; everything after the session "
    "starts, and every joiner, holds this set. Not a pane row.")
CFG_ROWFLAGS(world_holidays, kRowServer | kRowReplicated | kRowLive)
CFG_FLAG(net_hunger_shared, "net.hunger_shared", "net", false, "VOTVCOOP_NET_HUNGER_SHARED",
    L10N_MARK("Each player gets hungry slower the more players are in the game (about three quarters of the normal "
    "rate for two players, just over half for four), so a larger group does not need a "
    "matching mountain of food. Stamina and sleep are unchanged. Off by default."))
CFG_ROWFLAGS(net_hunger_shared, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(net_hunger_shared, L10N_MARK("Slower hunger in larger groups"))
CFG_ENUM(world_sleep_speedup, "world.sleep_speedup", "world", "everyone", "host|everyone|never", "VOTVCOOP_WORLD_SLEEP_SPEEDUP",
    L10N_MARK("Whose sleep speeds the world up. host: only the host's sleep does, as in single player, whatever the "
    "others are doing. everyone: the world speeds up only while every player is asleep, and drops back to normal "
    "speed the moment anyone is awake or joins. never: no one's sleep speeds the world up; every sleeper rests at "
    "normal speed."))
CFG_ROWFLAGS(world_sleep_speedup, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_sleep_speedup, L10N_MARK("Time speeds up while sleeping"))
// Source's FCVAR_REPLICATED shape (ragdoll_shared.cpp:711-713): the host's value is every client's; read at each fall's start.
CFG_FLAG(world_ragdoll_plush, "world.ragdoll_plush", "world", false, "VOTVCOOP_WORLD_RAGDOLL_PLUSH",
    L10N_MARK("Off: a fallen player falls in their own body. On: as the plush Kel, the single-player look. Applies from "
    "the next fall."))
CFG_ROWFLAGS(world_ragdoll_plush, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_ragdoll_plush, L10N_MARK("Fallen players fall as the plush Kel"))
CFG_FLAG(net_allow_player_cheats, "net.allow_player_cheats", "net", false, "VOTVCOOP_NET_ALLOW_PLAYER_CHEATS",
    L10N_MARK("Let the players in this game use the host's cheat tools: spawn items, add or remove points and trigger "
    "events. Their requests are sent to the host, which checks and runs each one; the host's own tools are always its "
    "own. While it is on, players see Items, Economy and Events under Player tools, each use is logged on the host's "
    "machine and shown in its chat, players are offered only the safe events and no explosives, and story events and "
    "anything that moves players stay the host's alone. Off by default."))
CFG_ROWFLAGS(net_allow_player_cheats, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(net_allow_player_cheats, L10N_MARK("Let players use cheats"))
CFG_INT(voice_jitter_threshold, "voice.jitter_threshold", "voice", 3, 0, 60, nullptr,
    "Jitter buffer: late-packet tolerance in frames before a reset.")
CFG_INT(voice_prebuffer_frames, "voice.prebuffer_frames", "voice", 5, 0, 60, nullptr,
    "Jitter buffer: frames buffered before playback starts.")
CFG_FLAG(voice_test_tone, "voice.test_tone", "voice", false, "VOTVCOOP_VOICE_TEST_TONE",
    "Dev: replace the microphone with a generated test tone.")
CFG_FLAG(voice_loopback, "voice.loopback", "voice", false, "VOTVCOOP_VOICE_LOOPBACK",
    "Dev: play your own transmitted voice back locally.")
CFG_FLAG(voice_through_game, "voice.through_game", "voice", true, "VOTVCOOP_VOICE_THROUGH_GAME",
    "Play other players' voices through the game's own sound (on, the default): the game's video camera records them and each voice "
    "comes from where its player stands. Off, the voices go to the output device chosen in the game's Settings screen, under "
    "Voice chat, instead.")

// The [content] section: this client's own say over what the host's custom content does here. A local pref, live.
// Fail-closed: a value that is neither a token nor readable governs as "fetch nothing and show nothing".
CFG_ENUM_FAILCLOSED(content_custom, "content.custom", "content", "ask", "ask|all|cached|off", "VOTVCOOP_CONTENT_CUSTOM",
    "Custom content from the host (pictures, printed models): ask = a window on joining decides, per server; all = "
    "download and show everything; cached = show only what this machine already holds; off = none. The host serves its "
    "own content whatever this says. Any other value, or a multivoid.ini that cannot be read, fetches and shows "
    "nothing until it is fixed.")
CFG_ROWFLAGS(content_custom, kRowLive)
CFG_LABEL(content_custom, L10N_MARK("Custom content"))

// The [dev] section, its own file: it grows with every drill, and the rows above are the product's.
#include "coop/config/config_registry_rows_dev.inc"
// The item-spawn drill's rows: their own file, one concept (the dev file above is at its size cap).
#include "coop/config/config_registry_rows_dev_item_spawn.inc"
// The seams drill's switch and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_seams.inc"
// The item-contents drill's red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_item_contents.inc"
// The farm drills' red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_farm.inc"
// The garden hose drill's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hose.inc"
// The voice engine's test tone and the reds of its drill: their own file, one concept.
#include "coop/config/config_registry_rows_dev_voice_engine.inc"
