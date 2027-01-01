// ui/mod_settings/mod_settings_rows.inc -- the TABLE of the mod's settings in the game's Settings screen: a line per row, in the
// order shown, by section. Included by mod_settings_rows.cpp (the table) and mod_settings_detail.h (the counts) under their macros.
//   MS_SECTION(id, header)                  a section: its header text, a name of the SectionId enum
//   MS_CHECK(row, section, label, desc) / MS_TEXT(..., hint)   a checkbox / a text box (MS_NICK: net.nick), `hint` when empty
//   MS_FLOAT(row, section, label, desc, lo, hi, decimals)   a float slider; lo..hi is the slider's range, the row's own clamps
//   MS_ENUM(row, section, label, desc, options)   a combo over an enum row (MS_FAILCLOSED, MS_PICK); `options` fills (token, label)
//   MS_SKIN(row, section, label, desc, read, write, list)   a skin: picture and list button; `list` fills (skin, label)
//   MS_COLOUR(row, section, label, desc) / MS_COLOUR_TEXT(..., hint)   the name colour: its preset combo and #RRGGBB box, in step
//   MS_ACTION(ident, section, label, desc, button, onPress) / MS_PLACE(..., read, button, onPress)   no row: a button that
//                                           calls onPress at once / the same with a folder, which `read` gives, beside it
//   MS_INFO(ident, section, label, desc, read) / MS_METER(ident, section, label, desc, lo, hi, read, shown)   no row: a short
//                                           text read at the screen's opening / a live reading on a slider that takes no pointer
// `label` and `desc` are catalogue msgids (L10N_MARK); a row that takes effect only at the next launch says so in its desc.
// Reset asks no confirmation, so it keeps the text rows, the host's rules and every MS_CHECK_KEPT / MS_FAILCLOSED_KEPT row: skin,
// colour, Master server and relay, Route (ICE), Voice chat, both name rows, the Custom plate rows and how much is kept on this PC.

MS_SECTION(kProfile, L10N_MARK_C("settings section", "Profile"))
MS_NICK(net_nick, kProfile, L10N_MARK("Your name"),
        L10N_MARK("The name other players see. Up to 20 characters."),
        L10N_MARK_C("field hint", "your name"))
MS_SKIN(player_skin, kProfile, L10N_MARK("Skin"),
        L10N_MARK("How you look. Players who don't have a skin mod see your backup skin."),
        profile::SkinRead, profile::SkinWrite, profile::OptionsSkin)
MS_ACTION(profile_add_skin, kProfile, L10N_MARK("Add a skin"),
          L10N_MARK("Opens the Skins screen: a Half-Life model (.mdl) becomes a skin."), L10N_MARK("Convert a model"),
          profile::AddSkin)
// Stands only while others may lack the skin picked above (profile::Shows).
MS_SKIN(player_backup_skin, kProfile, L10N_MARK("Backup skin"),
        L10N_MARK("Players who don't have your skin see this one."),
        profile::BackupRead, profile::BackupWrite, profile::OptionsBackupSkin)
MS_COLOUR(nick_color, kProfile, L10N_MARK("Name colour"),
          L10N_MARK("The colour of your name on nameplates, in the chat and in the player list. A player's own "
                    "nameplate style may show it white."))
MS_COLOUR_TEXT(nick_color, kProfile, L10N_MARK("Name colour (HEX)"),
               L10N_MARK("The same colour as #RRGGBB, such as #FF8900. Empty: no colour of your own. Any other text is not "
                         "saved."), "#RRGGBB")
MS_CHECK_KEPT(nameplate, kProfile, L10N_MARK("Show my name above my head"),
         L10N_MARK("Off: other players see no plate over you, neither name nor health."))
MS_CHECK_KEPT(net_show_my_name, kProfile, L10N_MARK("Show my name in server lists"),
         L10N_MARK("For you alone: people who look at the list see that you play there, and can find you by name. Hosts can "
                   "turn names off for their game. Works in full from the next game "
                   "you join or host."))

MS_SECTION(kConnection, L10N_MARK_C("settings section", "Connection"))
MS_CHECK_KEPT(net_online_services, kConnection, L10N_MARK("Master server and relay"),
         L10N_MARK("On: Multivoid uses its master server (the server list, join codes, NAT traversal, update checks) and its "
                   "TURN relays, so friends can join without port forwarding. The games you host are listed; a hidden one still "
                   "registers your IP, the game's name and version, and how many are playing, but not who.\n\nOff: Multivoid "
                   "contacts no server, unless you set a master server of your own or open the model catalog in Skins. "
                   "Join by IP still works, and so does hosting with Port forwarding (UDP) with Show in the server "
                   "browser unticked, over LAN and over a VPN such as Radmin too. A game in progress keeps its "
                   "connections until it ends."))
MS_FAILCLOSED_KEPT(net_ice, kConnection, L10N_MARK("Route (ICE)"),
              L10N_MARK("Who sees your IP. The game list never shows it, and the other guests in a game never get it.\n\n"
                        "Direct first: the host of a game you join sees it; when you host, so can anyone who tries to join, "
                        "even without the password. Relay only: when you join a game or host one with NAT traversal / relay, "
                        "only our relays and our server see it; you cannot join port forwarding games then. A NAT traversal / "
                        "relay game you host then needs the server list to start.\n\nIf you host with port forwarding, anyone "
                        "who tries to join can learn your IP, whichever you choose here. Applies to the next game you join or "
                        "host."),
              OptionsRoute)
MS_ENUM(net_lobby_hosting, kConnection, L10N_MARK("Connection type"),
        L10N_MARK("For the games you host.\n\nNAT traversal / relay: want it to just work? Leave this one. No port to open: "
                  "the mod connects you directly through NAT (ICE), or through the relay (TURN) when that fails.\n\nPort "
                  "forwarding (UDP): for those who set up their router themselves. Forward the UDP port (Multiplayer: Hosting) "
                  "to this PC, and friends join by your IP. Applies to the next game you host."),
        OptionsHosting)
MS_TEXT(net_master_custom, kConnection, L10N_MARK("Custom master server"),
        L10N_MARK("The address of another master server with its port, such as lists.example.org:8080. Restart the game, then "
                  "pick the Custom tab in Join a game."), L10N_MARK_C("field hint", "address:port"))

// A host's rules of the game: MS_SERVER_CHECK / _ENUM / _METRES / _PICK / _TEXT / _NUMBER (row, section[, options]) are the labelled
// server rows of the registry, each in the section of its own subject: label and description are the registry's own, and a
// change is written as /set writes it. ENUM is a combo over an enum row (a fail-closed one too), METRES a combo of distances
// over a float row (its token is centimetres), PICK a combo over a string row (it reads the value in force), TEXT a text box,
// NUMBER a text box over an int row (what the row refuses is not taken); TEXT and NUMBER take the box's hint as MS_TEXT does.
MS_SECTION(kHosting, L10N_MARK_C("settings section", "Hosting"))
MS_SERVER_ENUM(net_max_players, kHosting, OptionsPlayerLimit)
MS_SERVER_TEXT(net_description, kHosting, L10N_MARK_C("field hint", "(none)"))
MS_SERVER_NUMBER(net_port, kHosting, PortHint())
MS_SERVER_ENUM(net_relay, kHosting, OptionsRelay)
MS_SERVER_CHECK(net_list_names, kHosting)
MS_SERVER_CHECK(net_allow_other_builds, kHosting)

MS_SECTION(kCoopRules, L10N_MARK_C("settings section", "Co-op rules"))
MS_SERVER_CHECK(net_cheats, kCoopRules)
MS_SERVER_ENUM(net_allow_player_cheats, kCoopRules, OptionsCheats)
MS_SERVER_ENUM(world_sleep_speedup, kCoopRules, OptionsSleep)
MS_SERVER_CHECK(net_hunger_shared, kCoopRules)
MS_SERVER_PICK(world_holidays, kCoopRules, OptionsHolidays)
MS_SERVER_CHECK(world_backrooms, kCoopRules)
MS_SERVER_CHECK(world_doubles, kCoopRules)
MS_SERVER_CHECK(world_ragdoll_plush, kCoopRules)
// MS_SERVER_OWNED(ident, section, label, desc, options, read, write): a server rule kept outside the config, a combo that
// stages like a row through its own read and write, which Reset leaves. MS_SERVER_ACTION: an act a guest does not see.
// An owned row's label is marked in the catalogue's "settings row" context.
// The chat's channels are kept with the hosted server (its chat.json), so /set does not know them.
MS_SERVER_OWNED(chat_preset, kCoopRules, L10N_MARK_C("settings row", "Chat"),
                L10N_MARK("Who hears what players write in the chat."), chat_setting::Options, chat_setting::Read,
                chat_setting::Write)
MS_SERVER_ACTION(chat_setup, kCoopRules, L10N_MARK("Chat channels"),
                 L10N_MARK("Your own channels: names, who hears each, tabs."), L10N_MARK("Set up..."), chat_setting::SetUp)

MS_SECTION(kContent, L10N_MARK_C("settings section", "Custom content"))
MS_FAILCLOSED(content_custom, kContent, L10N_MARK("Custom content from servers"),
              L10N_MARK("Pictures, printed models and player skins of a host. Ask me when I join a server: you choose then, "
                        "for the files listed. An answer the mod remembers for a server covers later files too and "
                        "is used without asking. Download and show: downloads "
                        "everything. Show only what I already have: shows what is already on this PC. Don't show custom "
                        "content: nothing."),
              OptionsContent)
MS_ACTION(content_forget, kContent, L10N_MARK("Remembered servers"),
          L10N_MARK("Forgets your answers, so every server asks you again."), L10N_MARK("Forget"), content::AskForget)
MS_FAILCLOSED_KEPT(content_keep, kContent, L10N_MARK("Content cache"),
              L10N_MARK("Pictures, models and player skins from servers stay on this PC, so they are not downloaded again. "
                        "Over the limit the oldest go first. Nothing: deletes them all, and every join downloads again. "
                        "The model catalog keeps its own files, whatever is chosen here."),
              OptionsContentKeep)
MS_ACTION(content_clear, kContent, L10N_MARK("Clear the content cache"),
          L10N_MARK("Deletes what servers sent and the model catalog's files. A server can tell whether this PC already has "
                    "a file it names, also one from another server; clearing takes that away."),
          L10N_MARK("Clear..."), content::AskClear)

MS_SECTION(kVoice, L10N_MARK_C("settings section", "Voice chat"))
MS_CHECK_KEPT(voice_enabled, kVoice, L10N_MARK("Voice chat"),
         L10N_MARK("Hear and talk to other players. Applies when you next join or host; to silence everyone now, set "
                   "Volume of other players to 0."))
MS_FLOAT(voice_volume, kVoice, L10N_MARK("Volume of other players"),
         L10N_MARK("How loud everyone is for you. Volume and mute for one player: the Players button in the pause menu. "
                   "1 is normal."),
         0.0, 3.0, 2)
MS_ENUM(voice_mode, kVoice, L10N_MARK("Talk mode"),
        L10N_MARK("Push to talk: players near you hear you while you hold the key. The radio key reaches everyone at any "
                  "distance but is jammed while an event runs and in the backrooms. If the host turned Radio reaches everyone off, "
                  "it carries like a normal voice. Open mic: whenever you are louder than the activation threshold. Keys: Settings, Binds."),
        OptionsTalkMode)
MS_PICK(voice_mic_device, kVoice, L10N_MARK("Microphone"),
        L10N_MARK("The device your voice comes from."), OptionsMicrophones)
MS_FLOAT(voice_mic_gain_db, kVoice, L10N_MARK("Microphone gain (dB)"),
         L10N_MARK("Makes you louder or quieter for the others."), -40.0, 24.0, 0)
MS_CHECK(voice_echo_cancellation, kVoice, L10N_MARK("Echo cancellation"),
         L10N_MARK("For speakers: takes the game's own sound out of your microphone, so the others do not hear themselves "
                   "back. Adds 30 ms to your voice."))
MS_CHECK(voice_noise_suppression, kVoice, L10N_MARK("Noise suppression"),
         L10N_MARK("For speech: removes fans, keyboard clicks and hum from your microphone. Music is removed too."))
MS_FLOAT(voice_threshold_db, kVoice, L10N_MARK("Voice activation threshold (dB)"),
         L10N_MARK("In Open mic, how loud you must be to be heard. Set it just above the noise in your room."),
         -100.0, 0.0, 0)
MS_CHECK(voice_no_echo, kVoice, L10N_MARK("Don't repeat my voice"),
         L10N_MARK("On: what you say on the radio is never kept by the others and never played again."))
MS_METER(voice_mic_level, kVoice, L10N_MARK("Input level"),
         L10N_MARK("How loud you are at this moment. You are heard when it passes the Voice activation threshold above. It "
                   "moves only in a co-op game."),
         -100.0, 0.0, mic_level::Read, mic_level::Shown)
MS_CHECK(voice_through_game, kVoice, L10N_MARK("3D voice through the game's audio"),
         L10N_MARK("On: a voice comes from where the player stands, and the in-game video camera records it. Off: voices go "
                   "straight to the output device below."))
MS_PICK(voice_output_device, kVoice, L10N_MARK("Output device"),
        L10N_MARK("The device other players' voices play on. Works only while 3D voice through the game's audio is off."),
        OptionsSpeakers)
MS_SERVER_METRES(voice_distance_cm, kVoice, OptionsRange)
MS_SERVER_CHECK(voice_walls, kVoice)
MS_SERVER_CHECK(voice_radio_reach_all, kVoice)
MS_SERVER_CHECK(voice_radio_walkie, kVoice)
MS_SERVER_CHECK(voice_radio_haunts, kVoice)

MS_SECTION(kInterface, L10N_MARK_C("settings section", "Interface"))
MS_CHECK(ui_netstats, kInterface, L10N_MARK("Show network stats"),
         L10N_MARK("While you are connected to other players: ping, packet loss, and traffic down and up, per second and "
                   "in total, in the lower right corner."))
MS_PICK(ui_language, kInterface, L10N_MARK("Mod language"),
        L10N_MARK("The language of the mod's texts. Automatic follows the game's language. A change applies at once."),
        OptionsLanguage)
MS_CHECK(multiplayer_menu_off, kInterface, L10N_MARK("Hide Join a game in the main menu"),
         L10N_MARK("Takes our line off the main menu. Untick it to join a game. Hosting from Start game stays."))
MS_CHECK(ui_hide_thanks, kInterface, L10N_MARK("Hide the thanks list in the main menu"),
         L10N_MARK("Takes the list of people behind Multivoid off the main menu."))
MS_FLOAT(ui_chat_size, kInterface, L10N_MARK("Chat text size"),
         L10N_MARK("Makes the text of the chat bigger or smaller, on your screen only. 1 is the usual size."),
         0.75, 2.0, 2)

MS_SECTION(kMessages, L10N_MARK_C("settings section", "Messages"))
MS_ENUM(ui_messages_connecting, kMessages, L10N_MARK("Somebody is connecting"),
        L10N_MARK("Only the host gets these. With Enable info popups off in the game's own settings, popups go to the "
                  "chat."),
        OptionsMessage)
MS_ENUM(ui_messages_joins, kMessages, L10N_MARK("Joining and leaving"),
        L10N_MARK("When somebody comes into the game or leaves it. The host can turn these off for everyone."),
        OptionsMessage)
MS_ENUM(ui_messages_skins, kMessages, L10N_MARK("Skin changes"),
        L10N_MARK("When somebody changes their skin. The host can turn these off for everyone."),
        OptionsMessage)
MS_ENUM(ui_messages_shared_work, kMessages, L10N_MARK("Emails and signals"),
        L10N_MARK("When somebody deletes an email or catches a signal. The host can turn these off for everyone."),
        OptionsMessage)
MS_ENUM(ui_messages_host_rest, kMessages, L10N_MARK("Host sleeping or saving"),
        L10N_MARK("When the host sleeps or saves the game. A save that failed always shows. The host can turn these off for everyone."),
        OptionsMessage)
MS_ENUM(ui_messages_content, kMessages, L10N_MARK("New custom content"),
        L10N_MARK("When the host adds a picture, a 3D printer model or a player skin that you have not downloaded."),
        OptionsMessage)
MS_ENUM(ui_messages_rules, kMessages, L10N_MARK("Changed co-op rules"),
        L10N_MARK("When a co-op rule is changed. The host always reads what a guest changed."),
        OptionsMessage)
MS_ENUM(ui_messages_cheats, kMessages, L10N_MARK("Cheats players use"),
        L10N_MARK("Who spawned what, added points or started an event. The host gets these; the other players get them "
                  "too if the host allows it."),
        OptionsMessage)
MS_ENUM(ui_messages_answers, kMessages, L10N_MARK("Answers and warnings"),
        L10N_MARK("Why something you did was refused, and what you need to know. These always show."),
        OptionsAnswer)
MS_SERVER_CHECK(chat_joins, kMessages)
MS_SERVER_CHECK(chat_skin_changes, kMessages)
MS_SERVER_CHECK(chat_shared_work, kMessages)
MS_SERVER_CHECK(chat_host_rest, kMessages)
MS_SERVER_CHECK(chat_player_cheats, kMessages)

MS_SECTION(kNameplates, L10N_MARK_C("settings section", "Nameplates"))
MS_FAILCLOSED(ui_plate_preset, kNameplates, L10N_MARK("Style"),
              L10N_MARK("How you see the plates over others. Off: hides them all on your screen. Minimal: the name, the health only when hurt. HUD stats: the "
                        "health number, hunger and sleep. Terminal: the terminal font on a dark box, with ping and ten health "
                        "sticks. Classic bar: the name over a health bar. Custom: choose the parts below; they are grey for "
                        "the ready styles."),
              OptionsPlatePreset)
MS_FLOAT(ui_plate_size, kNameplates, L10N_MARK("Size"),
         L10N_MARK("Makes the plates bigger or smaller, on your screen only. 1 is the usual size."), 0.75, 1.75, 2)
MS_FAILCLOSED_KEPT(ui_plate_name_font, kNameplates, L10N_MARK("Name font"),
                   L10N_MARK("The game's menu font or its terminal font."),
                   OptionsPlateNameFont)
MS_FAILCLOSED_KEPT(ui_plate_name_colour, kNameplates, L10N_MARK("Colour of names"),
                   L10N_MARK("The colour each player picked, or white for all."),
                   OptionsPlateNameColour)
MS_CHECK_KEPT(ui_plate_ping, kNameplates, L10N_MARK("Show ping"),
              L10N_MARK("The player's ping after the name."))
MS_FAILCLOSED_KEPT(ui_plate_health, kNameplates, L10N_MARK("Health"),
                   L10N_MARK("Hidden, a number, a number only when hurt, ten sticks, or a bar."),
                   OptionsPlateHealth)
MS_FAILCLOSED_KEPT(ui_plate_health_place, kNameplates, L10N_MARK("Health position"),
                   L10N_MARK("Above or below the name, below hunger and sleep, or in one row with them (numbers only)."),
                   OptionsPlateHealthPlace)
MS_FAILCLOSED_KEPT(ui_plate_health_colours, kNameplates, L10N_MARK("Health colours"),
                   L10N_MARK("White to red, always red, or green to red."),
                   OptionsPlateHealthColours)
MS_CHECK_KEPT(ui_plate_hunger, kNameplates, L10N_MARK("Show hunger"),
              L10N_MARK("With the game's own icons."))
MS_CHECK_KEPT(ui_plate_sleep, kNameplates, L10N_MARK("Show sleep"),
              L10N_MARK("With the game's own icons."))
MS_CHECK_KEPT(ui_plate_voice, kNameplates, L10N_MARK("Voice icon"),
              L10N_MARK("The game's speaker beside the name while they talk, crossed out when they have muted their "
                        "microphone or turned voice off."))
MS_CHECK_KEPT(ui_plate_away, kNameplates, L10N_MARK("Away mark"),
              L10N_MARK("The game's computer picture before the name of a player who has been in the pause menu or in "
                        "another window for 3 seconds."))
MS_CHECK_KEPT(ui_plate_bubble, kNameplates, L10N_MARK("Chat bubble"),
              L10N_MARK("What they write in the chat, over the plate."))
MS_FAILCLOSED_KEPT(ui_plate_backdrop, kNameplates, L10N_MARK("Backdrop"),
                   L10N_MARK("A dark box behind the plate, for bright ground."),
                   OptionsPlateBackdrop)

// Where the mod's files lie (coop/mod_data/data_place): the player's own folder and the downloads', each changed at the next start.
MS_SECTION(kModFiles, L10N_MARK_C("settings section", "Mod files"))
MS_PLACE(place_files, kModFiles, L10N_MARK("Your files"),
         L10N_MARK("Player key, settings, bans, rights, guests' inventories and your own skins."), place::PersonalRead,
         L10N_MARK("Change..."), place::ChangePersonal)
MS_PLACE(place_downloaded, kModFiles, L10N_MARK("Downloaded files"),
         L10N_MARK("What hosts sent you: skins, pictures, 3D prints. Can be downloaded again."), place::DownloadedRead,
         L10N_MARK("Change..."), place::ChangeDownloaded)
MS_ACTION(help_settings_folder, kModFiles, L10N_MARK("Settings file"),
          L10N_MARK("The folder with multivoid.ini. A few rare settings are only there."), L10N_MARK("Open folder"),
          help::OpenSettingsFolder)

MS_SECTION(kHelp, L10N_MARK_C("settings section", "Help"))
MS_ACTION(help_report_bug, kHelp, L10N_MARK("Report a bug"),
          L10N_MARK("Saves a file about what went wrong, for you to attach on GitHub. Nothing is sent."),
          L10N_MARK("Write a report"), help::OpenReport)
MS_INFO(help_other_mods, kHelp, L10N_MARK("Other mods"), L10N_MARK("They are not tested in co-op."), help::ReadOtherMods)
