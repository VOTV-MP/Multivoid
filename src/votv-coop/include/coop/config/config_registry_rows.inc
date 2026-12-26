// coop/config/config_registry_rows.inc -- the one registry row list, X-macro'd: config_registry.h and .cpp expand it into
// the typed handles, the index enum, the row table and the row annotations, so every artifact comes from one list. The entry
// forms (ident is the C++ handle name, key the canonical ini spelling, desc the catalog's semantics; the generator adds the
// tokens, ranges and env twin): CFG_FLAG (ident, key, section, default, envVar, desc); CFG_INT and CFG_FLOAT add a range;
// CFG_ENUM takes the token list, an empty default being the unset sentinel of the role and ICE rows only; CFG_ENUM_FAILCLOSED
// adds the fail value its session layer holds (nullptr if not server-scope); CFG_STRING adds the seeded flag; CFG_IDENTITY has
// no default. A default is the value the code used before the registry or an alias of the one owning constant. Directly under a row: its RowFlag bits (CFG_ROWFLAGS), a plain-English name
// (CFG_LABEL), whose say its value is and what limits a Player row (CFG_SCOPE, CFG_BOUND), and, for every row but a Dev one,
// where a player changes it: CFG_PLACE(ident, Settings, Binds, Browser, HostWindow, PlayersPage or HostTools), or CFG_FILE_ONLY(ident,
// "why") for a row only multivoid.ini changes. CFG_FILE_NOTE(ident, "text") is a sentence only the .example file prints.

// An expansion defines every ROW KIND, so a new kind does not compile where it was forgotten, and only the ANNOTATIONS it
// uses: the others are empty by the definitions below, and every annotation is undefined again at the list's end.

#ifndef CFG_ROWFLAGS
#define CFG_ROWFLAGS(ident, flags)
#endif
#ifndef CFG_LABEL
#define CFG_LABEL(ident, text)
#endif
#ifndef CFG_SCOPE
#define CFG_SCOPE(ident, scope)
#endif
#ifndef CFG_PLACE
#define CFG_PLACE(ident, place)
#endif
#ifndef CFG_FILE_ONLY
#define CFG_FILE_ONLY(ident, why)
#endif
#ifndef CFG_BOUND
#define CFG_BOUND(ident, kind, text)
#endif
#ifndef CFG_FILE_NOTE
#define CFG_FILE_NOTE(ident, text)
#endif
#ifndef CFG_WORDS
#define CFG_WORDS(ident, alone, list)
#endif
#ifndef CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_DEFAULT_SCOPE
#endif
#ifndef CFG_DEV_END
#define CFG_DEV_END
#endif

// The [net] section.
CFG_FLAG(net_online_services, "net.online_services", "net", true, "VOTVCOOP_NET_ONLINE_SERVICES",
    L10N_MARK("When on, Multivoid contacts its server list for public games and for update and credits checks, and its relay for "
    "joining across the internet without port forwarding. It lists your hosted game; a game you hide still registers your IP, "
    "the game's name and version, and how many are playing (not who). When off, no new "
    "contact starts: play on your own network or over a VPN LAN such as Radmin, with Join by IP, or host with Port forwarding "
    "(UDP) with Show in the server browser unticked. A game already in progress keeps its connections until it ends."))
CFG_ROWFLAGS(net_online_services, kRowLive)
CFG_LABEL(net_online_services, L10N_MARK("Master server and relay"))
CFG_SCOPE(net_online_services, Machine)
CFG_PLACE(net_online_services, Settings)
CFG_STRING(net_nick, "net.nick", "net", kMyNameDefault, "VOTVCOOP_NET_NICK", true,
    "Your display name, shown to other players (nameplates, chat, the Players page).")
CFG_SCOPE(net_nick, Player)
CFG_PLACE(net_nick, Settings)
CFG_ROWFLAGS(net_nick, kRowPersonName)
CFG_BOUND(net_nick, Validated, "nick arbiter")
// Client scope: this player's own say over the server list showing their name. It is sent in the Join, so a
// client's change applies from its next join (never mid-session), the host's own entry follows the row at once, and
// the host's net.list_names still applies on top of both.
CFG_FLAG(net_show_my_name, "net.show_my_name", "net", true, "VOTVCOOP_NET_SHOW_MY_NAME",
    L10N_MARK("Whether the server list shows your name beside the server you are in, and whether a name search can "
    "find it. The server's own setting still applies: your name shows only when both allow it. It is sent when you "
    "join, so a change works in full from the next game you join or host."))
CFG_SCOPE(net_show_my_name, Player)
CFG_PLACE(net_show_my_name, Settings)
CFG_BOUND(net_show_my_name, Key, "net.list_names")
CFG_LABEL(net_show_my_name, L10N_MARK("Show my name in server lists"))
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
    "Password for the sessions you host. Empty means anyone may join; with one set, only players you give it to can.")
CFG_SCOPE(net_lobby_password, Host)
CFG_PLACE(net_lobby_password, HostWindow)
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
CFG_SCOPE(net_join_password, Machine)
CFG_FILE_ONLY(net_join_password, "a script's or a screenless join's: Join a game asks for the password")
// The host window's other answers, remembered like the password: the name friends see and whether the game shows in the server
// browser; and beside them the player limit and how friends reach it, which are Settings rows. Read where the window opens and
// where a host starts, so a set is followed.
CFG_STRING(net_lobby_name, "net.lobby_name", "net", "", "VOTVCOOP_NET_LOBBY_NAME", false,
    "The name of the sessions you host, as the server browser lists it. Empty means your display name plus 's game, or "
    "Multivoid game with Show my name in server lists off.")
CFG_SCOPE(net_lobby_name, Host)
CFG_PLACE(net_lobby_name, HostWindow)
CFG_ROWFLAGS(net_lobby_name, kRowLive | kRowPersonText)
CFG_FLAG(net_lobby_listed, "net.lobby_listed", "net", true, "VOTVCOOP_NET_LOBBY_LISTED",
    "Whether a game you host shows in the server browser. A game that is not shown is found by its join code only. "
    "It still registers your IP, the game's name and version, and how many "
    "are playing (not who) with the server list; that is how its join code works.")
CFG_SCOPE(net_lobby_listed, Host)
CFG_PLACE(net_lobby_listed, HostWindow)
CFG_ROWFLAGS(net_lobby_listed, kRowLive)
CFG_ENUM(net_lobby_hosting, "net.lobby_hosting", "net", "auto", "auto|direct", "VOTVCOOP_NET_LOBBY_HOSTING",
    "How the games you host are reached (Connection type): auto = NAT traversal / relay (no port to open), direct = port "
    "forwarding (UDP): friends connect to your IP, and you forward the port.")
CFG_SCOPE(net_lobby_hosting, Host)
CFG_PLACE(net_lobby_hosting, Settings)
CFG_STRING(net_server, "net.server", "net", "", "VOTVCOOP_NET_SERVER", false,
    "The server this install hosts: the name of its folder under multivoid_servers. "
    "Set from your nickname the first time you host; empty means you have not hosted yet.")
CFG_SCOPE(net_server, Host)
CFG_FILE_ONLY(net_server, "the mod writes it itself")
CFG_ROWFLAGS(net_server, kRowPersonText)
CFG_INT(net_port, "net.port", "net", ::coop::net::kDefaultPort, 1, 65535, "VOTVCOOP_NET_PORT",
    L10N_MARK("The UDP port your game listens on with Port forwarding. Friends outside your network can join only when it is "
              "forwarded to this PC in your router. A number from 1 to 65535; anything else is not taken. Applies to the next "
              "game you host. The default is 47621."))
CFG_SCOPE(net_port, Host)
CFG_PLACE(net_port, Settings)
CFG_ROWFLAGS(net_port, kRowServer)
CFG_LABEL(net_port, L10N_MARK("Port (UDP)"))
CFG_FILE_NOTE(net_port, "A test launch over lan listens on it too.")
CFG_ENUM(net_topology, "net.topology", "net", "lan", "lan|p2p", "VOTVCOOP_NET_TOPOLOGY",
    "Transport shape: lan = direct UDP, p2p = internet session via the signaling server "
    "(NAT traversal, no port forwarding needed).")
CFG_SCOPE(net_topology, Host)
CFG_FILE_ONLY(net_topology, "a script's transport choice: hosting from the menu sets its own")
// The official master is compiled in (protocol.h kOfficialMaster); this row is a second master the
// player runs themselves, the browser's Custom tab. Empty = none set. Read once at start.
CFG_STRING(net_master_custom, "net.master_custom", "net", "", "VOTVCOOP_NET_MASTER_CUSTOM", false,
    "Your own master server's address (host:port, TLS; http:// for a cleartext test). Adds a Custom "
    "tab to the server browser. Read at launch: a change applies after a restart.")
CFG_SCOPE(net_master_custom, Machine)
CFG_PLACE(net_master_custom, Settings)
CFG_ROWFLAGS(net_master_custom, kRowAddress)
CFG_STRING(net_master, "net.master", "net", "", nullptr, false,
    "Which master the server browser lists and where a game you host is listed: Public or "
    "Custom. Written when you pick a tab in the browser; empty means Public.")
CFG_SCOPE(net_master, Machine)
CFG_PLACE(net_master, Browser)
CFG_STRING(net_signaling, "net.signaling", "net", "", "VOTVCOOP_NET_SIGNALING", false,
    "Signaling (rendezvous) server for a P2P connection made WITHOUT a master (a test, or a "
    "host's gen: line). Empty means the chosen master's own. Games found in the server browser "
    "always use the one their master hands out.")
CFG_SCOPE(net_signaling, Machine)
CFG_FILE_ONLY(net_signaling, "a self-hoster's or a script's: the official flow needs no value here")
CFG_ROWFLAGS(net_signaling, kRowAddress)
CFG_STRING(net_signaling_token, "net.signaling_token", "net", "", "VOTVCOOP_NET_SIGNALING_TOKEN", false,
    "Access token for a self-hosted signaling server. The official flow mints per-session "
    "tokens automatically -- leave empty.")
CFG_SCOPE(net_signaling_token, Machine)
CFG_FILE_ONLY(net_signaling_token, "a self-hoster's or a script's: the official flow needs no value here")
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
CFG_SCOPE(net_host_identity, Machine)
CFG_FILE_ONLY(net_host_identity, "a self-hoster's or a script's: the official flow needs no value here")
CFG_STRING(net_stun, "net.stun", "net", "", "VOTVCOOP_NET_STUN", false,
    "STUN server list for NAT discovery (host:port, comma-separated). Empty = none; the master hands out "
    "its own when a session needs one.")
CFG_SCOPE(net_stun, Machine)
CFG_FILE_ONLY(net_stun, "a self-hoster's or a script's: the official flow needs no value here")
CFG_ROWFLAGS(net_stun, kRowAddress)
CFG_STRING(net_turn, "net.turn", "net", "", "VOTVCOOP_NET_TURN", false,
    "Static TURN relay server list. Empty = none; the master mints ephemeral TURN "
    "credentials when a session needs a relay.")
CFG_SCOPE(net_turn, Machine)
CFG_FILE_ONLY(net_turn, "a self-hoster's or a script's: the official flow needs no value here")
CFG_ROWFLAGS(net_turn, kRowAddress)
CFG_STRING(net_turn_user, "net.turn_user", "net", "", "VOTVCOOP_NET_TURN_USER", false,
    "Static TURN username (dev / self-hosted relays only).")
CFG_SCOPE(net_turn_user, Machine)
CFG_FILE_ONLY(net_turn_user, "a self-hoster's or a script's: the official flow needs no value here")
CFG_STRING(net_turn_pass, "net.turn_pass", "net", "", "VOTVCOOP_NET_TURN_PASS", false,
    "Static TURN password (dev / self-hosted relays only).")
CFG_SCOPE(net_turn_pass, Machine)
CFG_FILE_ONLY(net_turn_pass, "a self-hoster's or a script's: the official flow needs no value here")
CFG_ENUM_FAILCLOSED(net_ice, "net.ice", "net", "all", "all|relay", nullptr, "VOTVCOOP_NET_ICE",
    "What other players see of your IP (Route (ICE)). all = every path, direct first; relay = only "
    "through a TURN relay (the lobby master's, or net.turn), so peers see the relay's IP "
    "instead of yours, and joining a port forwarding game or by IP is refused, since that would "
    "show the host yours (hosting with port forwarding still publishes your IP). Any other value, or a "
    "multivoid.ini that cannot be read, refuses NAT traversal sessions and every direct join until "
    "it is fixed.")
CFG_SCOPE(net_ice, Machine)
CFG_PLACE(net_ice, Settings)

// The receive-boundary novelty cap (coop/comms/novelty_ledger.h). A letter the process has not drawn before is
// rasterised when it is first drawn, and chat text is the one attacker-controlled string in the process. These
// bound how fast new letters may enter, not the total (the ledger is monotone by design). Filed under [net]
// because what they police is an inbound peer field: the refusal happens beside the strict UTF-8 decode, not at
// any draw call.
CFG_INT(net_novelty_budget, "net.novelty_budget", "net", 512, 0, 100000, nullptr,
    "Never-before-seen codepoints one peer may introduce per window (0 = no cap). "
    "A text field that would exceed it is refused whole.")
CFG_SCOPE(net_novelty_budget, Machine)
CFG_FILE_ONLY(net_novelty_budget, "a flood bound: a wrong value throws honest players out")
CFG_INT(net_novelty_window_ms, "net.novelty_window_ms", "net", 10000, 100, 3600000, nullptr,
    "Length of the novelty budget window, in milliseconds.")
CFG_SCOPE(net_novelty_window_ms, Machine)
CFG_FILE_ONLY(net_novelty_window_ms, "a flood bound: a wrong value throws honest players out")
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
CFG_SCOPE(net_connect_cap, Host)
CFG_FILE_ONLY(net_connect_cap, "you would never know when to touch it")
CFG_INT(net_connect_window_s, "net.connect_window_s", "net", 30, 1, 3600,
    "VOTVCOOP_NET_CONNECT_WINDOW_S",
    "Host: length of the connection-cap window, in seconds; the refusal lasts as long.")
CFG_SCOPE(net_connect_window_s, Host)
CFG_FILE_ONLY(net_connect_window_s, "you would never know when to touch it")
// The host's bound on the messages each client sends (coop/net/receive_budget.h): a token bucket per seated client
// over every packet it sends but its streams, which have buckets of their own. The numbers sit far above what a
// client of this build sends (its tickers and pollers allow a few hundred a second together; measured runs peaked
// at 21) and below the rates that cost the host. Filed under [net] as a host policy on inbound traffic; a client
// past it is closed with MV-H32.
CFG_INT(net_reliable_burst, "net.reliable_burst", "net", 65536, 1024, 1048576, nullptr,
    "Host: messages one client may send at once before the rate below applies.")
CFG_SCOPE(net_reliable_burst, Host)
CFG_FILE_ONLY(net_reliable_burst, "a flood bound: a wrong value throws honest players out")
CFG_INT(net_reliable_rate, "net.reliable_rate", "net", 8000, 0, 1000000, nullptr,
    "Host: messages a second one client may send over time (0 = no bound). A client past both is "
    "disconnected with code MV-H32.")
CFG_SCOPE(net_reliable_rate, Host)
CFG_FILE_ONLY(net_reliable_rate, "a flood bound: a wrong value throws honest players out")

// The [player] section.
CFG_IDENTITY(player_skin, "player_skin", "player",
    "Persisted body-skin choice, rolled from the starter list on first launch. Change it "
    "in-game (Settings > Multiplayer: Profile).")
CFG_SCOPE(player_skin, Player)
CFG_PLACE(player_skin, Settings)
CFG_BOUND(player_skin, Validated, "IsValidSkinName")
CFG_STRING(player_backup_skin, "player_backup_skin", "player", "", nullptr, false,
    "The built-in skin other players see on you where your own skin is a pak they do not have. Empty: the last "
    "built-in skin you picked, else the stock body. Picking a built-in skin sets it.")
CFG_SCOPE(player_backup_skin, Player)
CFG_PLACE(player_backup_skin, Settings)
CFG_BOUND(player_backup_skin, Validated, "ShippedNumber")
CFG_FLAG(nameplate, "nameplate", "player", true, nullptr,
    "Show my name above my head. Off: other players no longer see the floating name and health over your "
    "head, including players who join later (also a row in Settings > Multiplayer: Profile).")
CFG_SCOPE(nameplate, Player)
CFG_PLACE(nameplate, Settings)
CFG_BOUND(nameplate, Node, "multivoid.plate.hide")
CFG_STRING(nick_color, "nick_color", "player", "unset", nullptr, false,
    "Your nickname color as RRGGBB hex, or unset. Pick it in-game (Settings > Multiplayer: Profile).")
CFG_SCOPE(nick_color, Player)
CFG_PLACE(nick_color, Settings)
CFG_BOUND(nick_color, Unbounded, "none by design: kick and ban are the host's tool")

// The [ui] section.
CFG_FLAG(ui_netstats, "ui.netstats", "ui", false, nullptr,
    "While you are connected to other players, shows your ping and how much data the game sends and receives, in the "
    "lower right corner.")
CFG_SCOPE(ui_netstats, Machine)
CFG_PLACE(ui_netstats, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_preset, "ui.plate_preset", "ui", "hud", "minimal|hud|terminal|classic|custom|off", nullptr, nullptr,
    "How the floating plate over another player is drawn, for you only. minimal = the name, with a number or a coloured "
    "health only when they are hurt; hud = the name, the health number, and hunger and sleep as the game's own icons; "
    "terminal = the name in the game's terminal font on a dark box, with ping and a ten-stick health row; classic = the name "
    "with a health bar under it; custom = the ui.plate.* rows below; off = no plate at all. Any other value is read as "
    "hud.")
CFG_SCOPE(ui_plate_preset, Machine)
CFG_PLACE(ui_plate_preset, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_name_font, "ui.plate.name_font", "ui", "ui", "ui|terminal", nullptr, nullptr,
    "Custom plate: the font of the name and the health text. ui = the menu font, terminal = the game's terminal font.")
CFG_SCOPE(ui_plate_name_font, Machine)
CFG_PLACE(ui_plate_name_font, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_name_colour, "ui.plate.name_colour", "ui", "own", "own|white", nullptr, nullptr,
    "Custom plate: the colour of the name. own = the colour that player picked, white = always white.")
CFG_SCOPE(ui_plate_name_colour, Machine)
CFG_PLACE(ui_plate_name_colour, Settings)
CFG_FLAG(ui_plate_ping, "ui.plate.ping", "ui", false, nullptr,
    "Custom plate: show the player's ping in grey after the name.")
CFG_SCOPE(ui_plate_ping, Machine)
CFG_PLACE(ui_plate_ping, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_health, "ui.plate.health", "ui", "hurt", "off|number|hurt|sticks|bar", nullptr, nullptr,
    "Custom plate: how health is shown. off = not shown, number = always a number, hurt = a number only below full health, "
    "sticks = ten sticks that empty as health drops, bar = a framed bar.")
CFG_SCOPE(ui_plate_health, Machine)
CFG_PLACE(ui_plate_health, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_health_place, "ui.plate.health_place", "ui", "below", "above|below|under_stats|stats", nullptr, nullptr,
    "Custom plate: where the health shows. above = its own line over the name, below = its own line under the name, "
    "under_stats = its own line under the hunger and sleep row (below the name when both are off), stats = in the hunger and "
    "sleep row, first, as a heart and the number. Sticks and the bar are too wide for that row and stand below the name.")
CFG_SCOPE(ui_plate_health_place, Machine)
CFG_PLACE(ui_plate_health_place, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_health_colours, "ui.plate.health_colours", "ui", "ramp", "ramp|red|greenred", nullptr, nullptr,
    "Custom plate: the colour of the health. ramp = white, then orange and red as health drops; red = the same red at every "
    "health; greenred = green, then yellow and red as health drops.")
CFG_SCOPE(ui_plate_health_colours, Machine)
CFG_PLACE(ui_plate_health_colours, Settings)
CFG_FLAG(ui_plate_hunger, "ui.plate.hunger", "ui", false, nullptr,
    "Custom plate: show the player's hunger as the game's drumstick icon and a number.")
CFG_SCOPE(ui_plate_hunger, Machine)
CFG_PLACE(ui_plate_hunger, Settings)
CFG_FLAG(ui_plate_sleep, "ui.plate.sleep", "ui", false, nullptr,
    "Custom plate: show the player's sleep as the game's stamina icon and a number.")
CFG_SCOPE(ui_plate_sleep, Machine)
CFG_PLACE(ui_plate_sleep, Settings)
CFG_FLAG(ui_plate_voice, "ui.plate.voice", "ui", true, nullptr,
    "Custom plate: show the game's speaker icon beside the name while the player talks, crossed out when they are muted.")
CFG_SCOPE(ui_plate_voice, Machine)
CFG_PLACE(ui_plate_voice, Settings)
CFG_FLAG(ui_plate_away, "ui.plate.away", "ui", true, nullptr,
    "Custom plate: show the game's computer picture before the name of a player who has been away from the game for 3 seconds.")
CFG_SCOPE(ui_plate_away, Machine)
CFG_PLACE(ui_plate_away, Settings)
CFG_FLAG(ui_plate_bubble, "ui.plate.bubble", "ui", true, nullptr,
    "Custom plate: show the player's last chat message above the plate.")
CFG_SCOPE(ui_plate_bubble, Machine)
CFG_PLACE(ui_plate_bubble, Settings)
CFG_ENUM_FAILCLOSED(ui_plate_backdrop, "ui.plate.backdrop", "ui", "off", "off|box", nullptr, nullptr,
    "Custom plate: off = no background, box = the game's dark box behind the plate.")
CFG_SCOPE(ui_plate_backdrop, Machine)
CFG_PLACE(ui_plate_backdrop, Settings)
CFG_FLOAT(ui_plate_size, "ui.plate.size", "ui", 1.0f, 0.75, 1.75, nullptr,
    "The size of the floating plates over other players, for you only, in every style: 1 is the plate's own size.")
CFG_SCOPE(ui_plate_size, Machine)
CFG_PLACE(ui_plate_size, Settings)
CFG_FLOAT(ui_chat_size, "ui.chat.size", "ui", 1.0f, 0.75, 2.0, nullptr,
    "The size of the chat's text, for this player only: 1 is the base size.")
CFG_SCOPE(ui_chat_size, Machine)
CFG_PLACE(ui_chat_size, Settings)
// Which system lines this player sees, and where: popup = the game's own popup (the chat while the game's popups setting is off),
// chat = the chat feed, off = not shown. By default a popup is about this player (an answer to what they did, a thing they must
// know) and the chat is about the others. coop/notice/hint_feed's wiring reads them; a host's chat.* row can silence a kind.
CFG_ENUM(ui_messages_connecting, "ui.messages.connecting", "ui", "chat", "popup|chat|off", nullptr,
    "Where the line saying somebody is connecting goes; only the host gets it.")
CFG_SCOPE(ui_messages_connecting, Machine)
CFG_PLACE(ui_messages_connecting, Settings)
CFG_ENUM(ui_messages_joins, "ui.messages.joins", "ui", "chat", "popup|chat|off", nullptr,
    "Where the lines of players joining and leaving go.")
CFG_SCOPE(ui_messages_joins, Machine)
CFG_PLACE(ui_messages_joins, Settings)
CFG_ENUM(ui_messages_skins, "ui.messages.skins", "ui", "chat", "popup|chat|off", nullptr,
    "Where the line of a player changing their skin goes.")
CFG_SCOPE(ui_messages_skins, Machine)
CFG_PLACE(ui_messages_skins, Settings)
CFG_ENUM(ui_messages_shared_work, "ui.messages.shared_work", "ui", "chat", "popup|chat|off", nullptr,
    "Where the lines of a deleted email or a caught signal go.")
CFG_SCOPE(ui_messages_shared_work, Machine)
CFG_PLACE(ui_messages_shared_work, Settings)
CFG_ENUM(ui_messages_host_rest, "ui.messages.host_rest", "ui", "chat", "popup|chat|off", nullptr,
    "Where the lines of the host sleeping or saving go; a save that failed is not one.")
CFG_SCOPE(ui_messages_host_rest, Machine)
CFG_PLACE(ui_messages_host_rest, Settings)
CFG_ENUM(ui_messages_content, "ui.messages.content", "ui", "chat", "popup|chat|off", nullptr,
    "Where the line saying the host added custom content this player has not downloaded goes.")
CFG_SCOPE(ui_messages_content, Machine)
CFG_PLACE(ui_messages_content, Settings)
CFG_ENUM(ui_messages_rules, "ui.messages.rules", "ui", "popup", "popup|chat|off", nullptr,
    "Where the lines of a changed co-op rule go.")
CFG_SCOPE(ui_messages_rules, Machine)
CFG_PLACE(ui_messages_rules, Settings)
CFG_ENUM(ui_messages_cheats, "ui.messages.cheats", "ui", "chat", "popup|chat|off", nullptr,
    "Where the lines of cheats players use go.")
CFG_SCOPE(ui_messages_cheats, Machine)
CFG_PLACE(ui_messages_cheats, Settings)
CFG_ENUM(ui_messages_answers, "ui.messages.answers", "ui", "popup", "popup|chat", nullptr,
    "Where the answers and warnings go (why something was refused, what the player needs to know); they always show.")
CFG_SCOPE(ui_messages_answers, Machine)
CFG_PLACE(ui_messages_answers, Settings)
CFG_STRING(ui_language, "ui.language", "ui", "auto", "VOTVCOOP_UI_LANGUAGE", false,
    "The language of the mod's own interface: auto follows the game's language, or name a locale "
    "such as zh_CN. A language without a catalogue shows English. A change made in the game applies at once.")
CFG_SCOPE(ui_language, Machine)
CFG_PLACE(ui_language, Settings)
CFG_STRING(browser_lastdirect, "browser.lastdirect", "ui", ::coop::net::kDefaultDirectAddr, nullptr, false,
    "The last address typed into the server browser's direct-connect box (remembered "
    "automatically). Its default names the port a host actually listens on (net.port), "
    "not Unreal's 7777, which nothing in the mod has ever bound. Replacing the address "
    "while keeping the port is the natural edit.")
CFG_SCOPE(browser_lastdirect, Machine)
CFG_PLACE(browser_lastdirect, Browser)
CFG_ROWFLAGS(browser_lastdirect, kRowAddress)
CFG_FLAG(browser_include_no_guests, "browser.include.no_guests", "ui", true, nullptr,
    "Show servers with nobody in them but the host in the server browser (remembered automatically from the checkbox on "
    "that screen).")
CFG_SCOPE(browser_include_no_guests, Machine)
CFG_PLACE(browser_include_no_guests, Browser)
CFG_FLAG(browser_include_full, "browser.include.full", "ui", true, nullptr,
    "Show servers that have no seat left in the server browser (remembered automatically from the checkbox on that screen).")
CFG_SCOPE(browser_include_full, Machine)
CFG_PLACE(browser_include_full, Browser)
CFG_FLAG(browser_include_locked, "browser.include.locked", "ui", true, nullptr,
    "Show servers that ask for a password in the server browser (remembered automatically from the checkbox on that "
    "screen).")
CFG_SCOPE(browser_include_locked, Machine)
CFG_PLACE(browser_include_locked, Browser)
CFG_FLAG(browser_include_cheats, "browser.include.cheats", "ui", true, nullptr,
    "Show servers that have cheats on in the server browser (remembered automatically from the checkbox on that screen).")
CFG_SCOPE(browser_include_cheats, Machine)
CFG_PLACE(browser_include_cheats, Browser)
CFG_FLAG(browser_include_other_versions, "browser.include.other_versions", "ui", true, nullptr,
    "Show servers you could not join, a different game version or mod build, in the server browser (remembered "
    "automatically from the checkbox on that screen).")
CFG_SCOPE(browser_include_other_versions, Machine)
CFG_PLACE(browser_include_other_versions, Browser)
CFG_FLAG(multiplayer_menu_off, "multiplayer_menu_off", "ui", false, "VOTVCOOP_MULTIPLAYER_MENU_OFF",
    "Set to 1 to hide the Join a game line in the main menu. Hosting from Start game and the Players page stay. Untick it to "
    "join a game.")
CFG_SCOPE(multiplayer_menu_off, Machine)
CFG_PLACE(multiplayer_menu_off, Settings)
CFG_FLAG(ui_hide_thanks, "ui.hide_thanks", "ui", false, "VOTVCOOP_UI_HIDE_THANKS",
    "Set to 1 to hide the thanks list in the main menu. The version lines stay, and the list is not fetched while it is hidden.")
CFG_SCOPE(ui_hide_thanks, Machine)
CFG_PLACE(ui_hide_thanks, Settings)
CFG_STRING(game_build_ack, "game_build_ack", "ui", "", nullptr, false,
    "The game build the version popup was last answered for, written by its 'Continue anyway': the popup "
    "is asked once per game build, not per launch. Empty: never answered.")
CFG_SCOPE(game_build_ack, Machine)
CFG_FILE_ONLY(game_build_ack, "the mod writes it itself")
CFG_STRING(mods_told, "mods_told", "ui", "", nullptr, false,
    "The set of other mods the popup about mods beside Multivoid last told, written when it says it: 'name version' "
    "items separated by '; '. The popup is said again when a mod or a version differs. Empty: nothing told.")
CFG_SCOPE(mods_told, Machine)
CFG_FILE_ONLY(mods_told, "the mod writes it itself")
CFG_STRING(settings_told, "settings_told", "ui", "", nullptr, false,
    "A short hash of the findings in multivoid.ini the player last answered in the Settings file dialog, written by that "
    "answer. The dialog opens again when the findings differ. Empty: nothing answered.")
CFG_SCOPE(settings_told, Machine)
CFG_FILE_ONLY(settings_told, "the mod writes it itself")
CFG_STRING(ui_event_binds, "ui.event_binds", "ui", "", nullptr, false,
    "The keys bound to events in the Tools window (Events), written by its Bind buttons: name=vk or name=mods:vk items "
    "separated by commas (mods 1 Ctrl, 2 Shift, 4 Alt; vk a Windows key code). Read with bounds: a value past 8192 "
    "characters, an item past 96, an unknown event, a bare modifier, or a key two events claim is ignored, and a key "
    "the game binds itself or one of Multivoid's own (the keys of the Binds screen) is "
    "removed; the ping's, the screenshot's and the cheats' keys give way to a saved bind. Empty: no event is bound.")
CFG_SCOPE(ui_event_binds, Machine)
CFG_PLACE(ui_event_binds, HostTools)
CFG_STRING(chat_key, "chat.key", "ui", "T", nullptr, false,
    "The chat key, which opens the typing bar: a single letter or digit, or a virtual-key number. Empty = the default, T.")
CFG_SCOPE(chat_key, Machine)
CFG_PLACE(chat_key, Binds)
CFG_STRING(ui_menu_key, "ui.menu_key", "ui", "0x70", nullptr, false,
    "The server list's key in the main menu: a single letter or digit, or a virtual-key number (0x70 is F1). Empty = the "
    "default, F1.")
CFG_SCOPE(ui_menu_key, Machine)
CFG_PLACE(ui_menu_key, Binds)
CFG_STRING(cheats_menu_key, "cheats.menu_key", "cheats", "0x70", nullptr, false,
    "The cheat menu's key in a world, while cheats are on: a single letter or digit, or a virtual-key number (0x70 is F1). "
    "Empty = the default, F1.")
CFG_SCOPE(cheats_menu_key, Machine)
CFG_PLACE(cheats_menu_key, Binds)
CFG_STRING(cheats_camera_key, "cheats.camera_key", "cheats", "0x24", nullptr, false,
    "The free camera's key, while cheats are on: a single letter or digit, or a virtual-key number (0x24 is Home). Empty = "
    "no camera key.")
CFG_SCOPE(cheats_camera_key, Machine)
CFG_PLACE(cheats_camera_key, Binds)
CFG_STRING(ui_screenshot_key, "ui.screenshot_key", "ui", "0x7B", nullptr, false,
    "The screenshot key, which saves a picture of the game's window into coop-screenshots beside the game: a single letter "
    "or digit, or a virtual-key number (0x7B is F12). Empty = no screenshot key.")
CFG_SCOPE(ui_screenshot_key, Machine)
CFG_PLACE(ui_screenshot_key, Binds)

// The [voice] section.
CFG_FLAG(voice_enabled, "voice.enabled", "voice", true, "VOTVCOOP_VOICE_ENABLED",
    "Master switch for voice chat. A change applies when you next join or host.")
CFG_SCOPE(voice_enabled, Player)
CFG_PLACE(voice_enabled, Settings)
CFG_BOUND(voice_enabled, Node, "multivoid.mute")
CFG_ENUM(voice_mode, "voice.mode", "voice", "ptt", "ptt|activation", "VOTVCOOP_VOICE_MODE",
    "Voice transmit mode: ptt = push-to-talk, activation = voice-activated.")
CFG_SCOPE(voice_mode, Player)
CFG_PLACE(voice_mode, Settings)
CFG_BOUND(voice_mode, Node, "multivoid.mute")
CFG_STRING(voice_ptt_key, "voice.ptt_key", "voice", "G", "VOTVCOOP_VOICE_PTT_KEY", false,
    "Push-to-talk key: a single letter, or a virtual-key number.")
CFG_SCOPE(voice_ptt_key, Machine)
CFG_PLACE(voice_ptt_key, Binds)
CFG_STRING(voice_radio_ptt_key, "voice.radio_ptt_key", "voice", "H", "VOTVCOOP_VOICE_RADIO_PTT_KEY", false,
    "Radio key: hold to talk to every player at once, at any distance, over static, unless the host turned that off. "
    "Empty = disabled.")
CFG_SCOPE(voice_radio_ptt_key, Machine)
CFG_PLACE(voice_radio_ptt_key, Binds)
CFG_STRING(voice_whisper_key, "voice.whisper_key", "voice", "", nullptr, false,
    "Whisper key (reduced voice range while held). Empty = disabled.")
CFG_SCOPE(voice_whisper_key, Machine)
CFG_PLACE(voice_whisper_key, Binds)
CFG_STRING(voice_mute_key, "voice.mute_key", "voice", "", nullptr, false,
    "Microphone mute toggle key. Empty = disabled.")
CFG_SCOPE(voice_mute_key, Machine)
CFG_PLACE(voice_mute_key, Binds)
CFG_STRING(ping_key, "ping.key", "voice", "B", nullptr, false,
    "The ping key, which marks the spot you look at: a single letter or digit, or a virtual-key number (0x05 is the first "
    "side mouse button). Empty = no ping key.")
CFG_SCOPE(ping_key, Machine)
CFG_PLACE(ping_key, Binds)
CFG_FLOAT(voice_threshold_db, "voice.threshold_db", "voice", -50.0f, -120, 20, "VOTVCOOP_VOICE_THRESHOLD_DB",
    "Voice-activation threshold in dB: speech louder than this transmits (activation mode).")
CFG_SCOPE(voice_threshold_db, Machine)
CFG_PLACE(voice_threshold_db, Settings)
CFG_FLOAT(voice_mic_gain_db, "voice.mic_gain_db", "voice", 0.0f, -60, 60, nullptr,
    "Microphone gain in dB applied before sending.")
CFG_SCOPE(voice_mic_gain_db, Player)
CFG_PLACE(voice_mic_gain_db, Settings)
CFG_BOUND(voice_mic_gain_db, Node, "multivoid.mute")
CFG_FLAG(voice_noise_suppression, "voice.noise_suppression", "voice", true, "VOTVCOOP_VOICE_NOISE_SUPPRESSION",
    "Take the noise of the room (fans, keys, hum) out of the microphone before sending (on, the default).")
CFG_SCOPE(voice_noise_suppression, Player)
CFG_PLACE(voice_noise_suppression, Settings)
CFG_BOUND(voice_noise_suppression, Node, "multivoid.mute")
CFG_STRING(voice_mic_device, "voice.mic_device", "voice", "", nullptr, false,
    "Capture device name; empty = system default. Pick it in Settings > Multiplayer: Voice chat.")
CFG_SCOPE(voice_mic_device, Machine)
CFG_PLACE(voice_mic_device, Settings)
CFG_ROWFLAGS(voice_mic_device, kRowPersonText)
CFG_STRING(voice_output_device, "voice.output_device", "voice", "", nullptr, false,
    "Playback device name; empty = system default. Pick it in Settings > Multiplayer: Voice chat.")
CFG_SCOPE(voice_output_device, Machine)
CFG_PLACE(voice_output_device, Settings)
CFG_ROWFLAGS(voice_output_device, kRowPersonText)
CFG_FLOAT(voice_volume, "voice.volume", "voice", 1.0f, 0, 10, nullptr,
    "Master playback volume multiplier for incoming voice.")
CFG_SCOPE(voice_volume, Machine)
CFG_PLACE(voice_volume, Settings)
CFG_FLOAT(voice_distance_cm, "voice.distance_cm", "voice", 4800.0f, 0, 1000000, nullptr,
    L10N_MARK("How far a voice carries. One value for everyone in the game. A whisper always stays near."))
CFG_SCOPE(voice_distance_cm, Server)
CFG_PLACE(voice_distance_cm, Settings)
CFG_ROWFLAGS(voice_distance_cm, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_distance_cm, L10N_MARK("Voice range"))
CFG_FILE_NOTE(voice_distance_cm, "In centimetres; 0 is unlimited.")
CFG_FLAG(voice_walls, "voice.walls", "voice", true, "VOTVCOOP_VOICE_WALLS",
    L10N_MARK("On: a voice behind a wall, a floor or a closed door is quieter and duller. An open doorway lets it through. "
              "The radio is not affected."))
CFG_SCOPE(voice_walls, Server)
CFG_PLACE(voice_walls, Settings)
CFG_ROWFLAGS(voice_walls, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_walls, L10N_MARK("Walls muffle voices"))
CFG_FLAG(voice_radio_reach_all, "voice.radio_reach_all", "voice", true, "VOTVCOOP_VOICE_RADIO_REACH_ALL",
    L10N_MARK("Off: the radio key carries only as far as the voice range, like a normal voice."))
CFG_SCOPE(voice_radio_reach_all, Server)
CFG_PLACE(voice_radio_reach_all, Settings)
CFG_ROWFLAGS(voice_radio_reach_all, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_radio_reach_all, L10N_MARK("Radio reaches everyone"))
CFG_FLAG(voice_radio_walkie, "voice.radio_walkie", "voice", true, "VOTVCOOP_VOICE_RADIO_WALKIE",
    L10N_MARK("On: the radio works only with a walkie-talkie switched on, and only while the radio tower works. What "
              "you say, by key or by Open mic, then goes on the air. The shop sells walkie-talkies. Off: the radio key works for everyone."))
CFG_SCOPE(voice_radio_walkie, Server)
CFG_PLACE(voice_radio_walkie, Settings)
CFG_ROWFLAGS(voice_radio_walkie, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_radio_walkie, L10N_MARK("Radio needs a walkie-talkie"))
CFG_FLAG(voice_radio_haunts, "voice.radio_haunts", "voice", true, "VOTVCOOP_VOICE_RADIO_HAUNTS",
    L10N_MARK("On: walkie-talkies sometimes, rarely, play what nobody is saying now. A friend's old phrase is one of them: voices "
              "are kept only in memory, only until the game ends. Off: nothing is kept and nothing plays."))
CFG_SCOPE(voice_radio_haunts, Server)
CFG_PLACE(voice_radio_haunts, Settings)
CFG_ROWFLAGS(voice_radio_haunts, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(voice_radio_haunts, L10N_MARK("Strange things on the radio"))
CFG_FLAG(voice_no_echo, "voice.no_echo", "voice", false, "VOTVCOOP_VOICE_NO_ECHO",
    L10N_MARK("On: what you say on the radio is never kept by the others and never played again."))
CFG_SCOPE(voice_no_echo, Machine)
CFG_PLACE(voice_no_echo, Settings)
CFG_LABEL(voice_no_echo, L10N_MARK("Don't repeat my voice"))
CFG_FLAG(chat_joins, "chat.joins", "ui", true, nullptr,
    L10N_MARK("When other players connect, join and leave. Off: nobody in your game sees them, you included."))
CFG_SCOPE(chat_joins, Server)
CFG_PLACE(chat_joins, Settings)
CFG_ROWFLAGS(chat_joins, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(chat_joins, L10N_MARK("Tell everyone when someone joins or leaves"))
CFG_FLAG(chat_skin_changes, "chat.skin_changes", "ui", false, nullptr,
    L10N_MARK("Off: nobody in your game sees them, you included."))
CFG_SCOPE(chat_skin_changes, Server)
CFG_PLACE(chat_skin_changes, Settings)
CFG_ROWFLAGS(chat_skin_changes, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(chat_skin_changes, L10N_MARK("Tell everyone about skin changes"))
CFG_FLAG(chat_shared_work, "chat.shared_work", "ui", true, nullptr,
    L10N_MARK("Off: nobody in your game sees them, you included."))
CFG_SCOPE(chat_shared_work, Server)
CFG_PLACE(chat_shared_work, Settings)
CFG_ROWFLAGS(chat_shared_work, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(chat_shared_work, L10N_MARK("Tell everyone about emails and signals"))
CFG_FLAG(chat_host_rest, "chat.host_rest", "ui", true, nullptr,
    L10N_MARK("Off: nobody in your game sees them, you included. A save that failed is always told."))
CFG_SCOPE(chat_host_rest, Server)
CFG_PLACE(chat_host_rest, Settings)
CFG_ROWFLAGS(chat_host_rest, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(chat_host_rest, L10N_MARK("Tell everyone when the host sleeps or saves"))
CFG_FLAG(chat_player_cheats, "chat.player_cheats", "ui", false, nullptr,
    L10N_MARK("Off: only the host is told. On: the other players are too. The host's own cheats are not announced."))
CFG_SCOPE(chat_player_cheats, Server)
CFG_PLACE(chat_player_cheats, Settings)
CFG_ROWFLAGS(chat_player_cheats, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(chat_player_cheats, L10N_MARK("Tell everyone when a player uses cheats"))
CFG_FLAG(net_allow_other_builds, "net.allow_other_builds", "net", false, "VOTVCOOP_NET_ALLOW_OTHER_BUILDS",
    L10N_MARK("Lets in players with an unsigned build of the mod when yours is a release build, or the other way round. "
              "The game version and build number must still match."))
CFG_SCOPE(net_allow_other_builds, Host)
CFG_PLACE(net_allow_other_builds, Settings)
CFG_ROWFLAGS(net_allow_other_builds, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(net_allow_other_builds, L10N_MARK("Allow other mod builds"))
CFG_ENUM(net_max_players, "net.max_players", "net", "4", "2|4|8|16", "VOTVCOOP_NET_MAX_PLAYERS",
    L10N_MARK("How many can play at once, you included. A lower number removes nobody who is already in."))
CFG_SCOPE(net_max_players, Host)
CFG_PLACE(net_max_players, Settings)
// Replicated for display, as net.allow_other_builds is: the host's admission is the only reader of the limit. A joined player's
// session layer holds the host's value; no screen shows it to a joiner today (the settings screen hides every host setting
// from a client). MTA tells its joined clients the new maximum (CStaticFunctionDefinitions.cpp:10483). A client's own value
// never reaches the session.
CFG_ROWFLAGS(net_max_players, kRowServer | kRowReplicated | kRowLive)
CFG_LABEL(net_max_players, L10N_MARK("Player limit"))
// The two rows the host tells the master (coop/net/announce_facts): server-scope and live, not replicated, since
// nothing in a session reads either on a client; the browser gets both from the master.
CFG_FLAG(net_list_names, "net.list_names", "net", true, "VOTVCOOP_NET_LIST_NAMES",
    L10N_MARK("For your whole game: people see in the list who is playing. A player who hides their own name stays hidden; a "
              "game with a password shows none. To hide only your own name: Profile."))
CFG_SCOPE(net_list_names, Host)
CFG_PLACE(net_list_names, Settings)
CFG_ROWFLAGS(net_list_names, kRowServer | kRowLive)
CFG_LABEL(net_list_names, L10N_MARK("Show the players of my game in the list"))
CFG_STRING(net_description, "net.description", "net", "", "VOTVCOOP_NET_DESCRIPTION", false,
    L10N_MARK("A few words about your game for people who pick it in the list. Up to 240 Latin letters, about 120 Russian "
              "or 80 Chinese; the rest is cut off. Changes show there within a minute."))
CFG_SCOPE(net_description, Host)
CFG_PLACE(net_description, Settings)
CFG_ROWFLAGS(net_description, kRowServer | kRowLive | kRowPersonText)
CFG_LABEL(net_description, L10N_MARK("Server description"))
CFG_FILE_NOTE(net_description, "Up to 240 bytes; longer text is cut.")
CFG_FLAG(world_backrooms, "world.backrooms", "world", true, nullptr,
    L10N_MARK("A player who falls through the world lands alone in the backrooms or one of two secret maps. Off: falling "
              "through takes nobody there. Who is there already may finish the visit."))
CFG_SCOPE(world_backrooms, Server)
CFG_PLACE(world_backrooms, Settings)
CFG_ROWFLAGS(world_backrooms, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_backrooms, L10N_MARK("Allow the backrooms"))
CFG_FLAG(world_doubles, "world.doubles", "world", true, "VOTVCOOP_WORLD_DOUBLES",
    L10N_MARK("On: now and then, rarely, a player may see a friend far off who is somewhere else. The radio is the way to find out. "
              "Only with two or more players."))
CFG_SCOPE(world_doubles, Server)
CFG_PLACE(world_doubles, Settings)
CFG_ROWFLAGS(world_doubles, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_doubles, L10N_MARK("Doubles"))
// The value is auto (the host's own date decides, as in single player), none, or a comma-separated set of halloween,
// christmas, easter and april1st. A joiner takes the host's set for the world's holiday decorations, the witch broom, the
// winter and the ATV's April Fools look; things the host's world decided when it loaded keep the date-based holidays, and
// everything after the session starts, and every joiner, holds this set.
CFG_STRING(world_holidays, "world.holidays", "world", "auto", "VOTVCOOP_HOLIDAYS", false,
    L10N_MARK("Which holiday the world celebrates. By the date is the game's own way. The host's world changes at once; "
              "things already placed stay. Players who are already in see it when they join again."))
CFG_SCOPE(world_holidays, Server)
CFG_PLACE(world_holidays, Settings)
CFG_ROWFLAGS(world_holidays, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_holidays, L10N_MARK("Holidays"))
CFG_WORDS(world_holidays, "auto|none", "halloween|christmas|easter|april1st")
// What the host's world came to from the choice above (coop/world/holiday_sync): the set a joiner's world takes, written by
// that module alone.
CFG_STRING(world_holidays_today, "world.holidays_today", "world", "auto", nullptr, false,
    "The holidays the host's world came to. The mod writes it; no file line, variable or command does.")
CFG_SCOPE(world_holidays_today, Server)
CFG_ROWFLAGS(world_holidays_today, kRowServer | kRowReplicated | kRowLive | kRowResult)
CFG_FLAG(net_hunger_shared, "net.hunger_shared", "net", false, "VOTVCOOP_NET_HUNGER_SHARED",
    L10N_MARK("The more players, the slower everyone gets hungry: 0.74 of the usual speed with two, 0.54 with four, 0.40 "
              "with eight."))
CFG_SCOPE(net_hunger_shared, Server)
CFG_PLACE(net_hunger_shared, Settings)
CFG_ROWFLAGS(net_hunger_shared, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(net_hunger_shared, L10N_MARK("Slower hunger in larger groups"))
CFG_ENUM(world_sleep_speedup, "world.sleep_speedup", "world", "everyone", "host|everyone|never", "VOTVCOOP_WORLD_SLEEP_SPEEDUP",
    L10N_MARK("Who must sleep for the night to pass quickly. Only the host sleeping: the host alone, as in single player. "
              "Everyone asleep: all players at once. Never: the clock always runs as usual."))
CFG_SCOPE(world_sleep_speedup, Server)
CFG_PLACE(world_sleep_speedup, Settings)
CFG_ROWFLAGS(world_sleep_speedup, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_sleep_speedup, L10N_MARK("Time speeds up while sleeping"))
// Source's FCVAR_REPLICATED shape (ragdoll_shared.cpp:711-713): the host's value is every client's; read at each fall's start.
CFG_FLAG(world_ragdoll_plush, "world.ragdoll_plush", "world", false, "VOTVCOOP_WORLD_RAGDOLL_PLUSH",
    L10N_MARK("On: a player who falls down turns into the plush Kel, as in single player. Off: they fall in their own body."))
CFG_SCOPE(world_ragdoll_plush, Server)
CFG_PLACE(world_ragdoll_plush, Settings)
CFG_ROWFLAGS(world_ragdoll_plush, kRowServer | kRowReplicated | kRowLive | kRowNotify)
CFG_LABEL(world_ragdoll_plush, L10N_MARK("Fallen players look like the plush Kel"))
// The one switch of every cheat, for this install as for a session: the game's own sv_cheats (Source's FCVAR_CHEAT
// gate). coop/cheats/world_cheats answers it.
CFG_FLAG(net_cheats, "net.cheats", "net", false, "VOTVCOOP_NET_CHEATS",
    L10N_MARK("Items, money, creatures, events and the free camera, in one menu: F1 in the game, unless you changed it in "
              "Binds. Works in every mode and with every "
              "save, also when you play alone. In a co-op game every player is told.\n\nThey are the host's alone. What "
              "the other players get is set by \"Let players use cheats\" below."))
CFG_SCOPE(net_cheats, Server)
CFG_PLACE(net_cheats, Settings)
CFG_ROWFLAGS(net_cheats, kRowServer | kRowReplicated | kRowLive | kRowNotify | kRowGrantsCheats)
CFG_LABEL(net_cheats, L10N_MARK("Cheats"))
CFG_ENUM_FAILCLOSED(net_allow_player_cheats, "net.allow_player_cheats", "net", "by_mode", "by_mode|yes|no", "no",
    "VOTVCOOP_NET_ALLOW_PLAYER_CHEATS",
    L10N_MARK("By game mode: players get the Sandbox menu in Sandbox games only. Yes: the Sandbox menu, items, points, "
              "the free camera, a teleport to the host and events that cannot break the save, in every mode. No: none of "
              "it.\n\nThe host "
              "can decide for one player on the Players page."))
CFG_SCOPE(net_allow_player_cheats, Server)
CFG_PLACE(net_allow_player_cheats, Settings)
CFG_ROWFLAGS(net_allow_player_cheats, kRowServer | kRowReplicated | kRowLive | kRowNotify | kRowGrantsCheats)
CFG_LABEL(net_allow_player_cheats, L10N_MARK("Let players use cheats"))
CFG_INT(voice_jitter_threshold, "voice.jitter_threshold", "voice", 3, 0, 60, nullptr,
    "Jitter buffer: late-packet tolerance in frames before a reset.")
CFG_SCOPE(voice_jitter_threshold, Machine)
CFG_FILE_ONLY(voice_jitter_threshold, "the mod should do it itself")
CFG_INT(voice_prebuffer_frames, "voice.prebuffer_frames", "voice", 5, 0, 60, nullptr,
    "Jitter buffer: frames buffered before playback starts.")
CFG_SCOPE(voice_prebuffer_frames, Machine)
CFG_FILE_ONLY(voice_prebuffer_frames, "the mod should do it itself")
CFG_FLAG(voice_through_game, "voice.through_game", "voice", true, "VOTVCOOP_VOICE_THROUGH_GAME",
    "Play other players' voices through the game's own sound (on, the default): the game's video camera records them and each voice "
    "comes from where its player stands. Off, the voices go to the output device chosen in "
    "Settings > Multiplayer: Voice chat, instead.")
CFG_SCOPE(voice_through_game, Machine)
CFG_PLACE(voice_through_game, Settings)

// The [content] section: this client's own say over what the host's custom content does here. A local pref, live.
// Fail-closed: a value that is neither a token nor readable governs as "fetch nothing and show nothing".
CFG_ENUM_FAILCLOSED(content_custom, "content.custom", "content", "ask", "ask|all|cached|off", nullptr, "VOTVCOOP_CONTENT_CUSTOM",
    "Custom content from the host (pictures, printed models, player skins): ask = a window on joining decides, per server, for the "
    "files it lists (Remember: for later ones too); all = "
    "download and show everything; cached = show only what this machine already holds; off = none. The host serves its "
    "own content whatever this says. Any other value, or a multivoid.ini that cannot be read, fetches and shows "
    "nothing until it is fixed.")
CFG_SCOPE(content_custom, Machine)
CFG_PLACE(content_custom, Settings)
CFG_ROWFLAGS(content_custom, kRowLive)
CFG_LABEL(content_custom, L10N_MARK("Custom content"))
CFG_ENUM_FAILCLOSED(content_keep, "content.keep", "content", "1024", "off|256|1024|4096|16384", nullptr, "VOTVCOOP_CONTENT_KEEP",
    "How much of what servers sent this machine keeps, in megabytes, so that it is not downloaded again: off keeps nothing and "
    "deletes what is kept; past the bound the oldest go first. Any other value, or a multivoid.ini that cannot be read, writes "
    "and deletes nothing until it is fixed.")
CFG_SCOPE(content_keep, Machine)
CFG_PLACE(content_keep, Settings)
CFG_ROWFLAGS(content_keep, kRowLive)
CFG_LABEL(content_keep, L10N_MARK("Content cache"))

// The [dev] section, its own file: it grows with every drill, and the rows above are the product's. A row between this
// line and CFG_DEV_END that says no scope is Dev; a row after CFG_DEV_END must say its scope.
CFG_DEV_DEFAULT_SCOPE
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
// The microphone's noise drill and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_noise.inc"
// The computer's power drill's arm and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_laptop_power.inc"
// The base computer's loose parts: their drill's arm and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_pc_parts.inc"
// The [net] and [voice] rows only a test or a drill sets (the fake link, the send-rate knobs, the role and peer, the
// voice tone and loopback): their own file, one concept.
#include "coop/config/config_registry_rows_dev_test_knobs.inc"
// End of the [dev] rows: a row below this line is a product row and declares its CFG_SCOPE.
CFG_DEV_END
#undef CFG_ROWFLAGS
#undef CFG_LABEL
#undef CFG_SCOPE
#undef CFG_PLACE
#undef CFG_FILE_ONLY
#undef CFG_BOUND
#undef CFG_FILE_NOTE
#undef CFG_WORDS
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_DEV_END
