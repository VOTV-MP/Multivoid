// ui/mod_settings/mod_settings_rows.inc -- the TABLE of the mod's own settings in the game's Settings screen: a line per row, in the
// order shown, by section. Included by mod_settings_rows.cpp (the table) and mod_settings_detail.h (the counts) under their macros.
//   MS_SECTION(id, header)                        a section: its header text, a name of the SectionId enum
//   MS_CHECK(row, section, label, desc)           a checkbox over a flag row
//   MS_FLOAT(row, section, label, desc, lo, hi, decimals)   a float slider; lo..hi is the slider's range, the row's own clamps
//   MS_ENUM(row, section, label, desc, options)   a combo over an enum row (MS_FAILCLOSED, MS_PICK: a fail-closed / a free-string
//                                                 row); `options` fills the (token, label) list
//   MS_TEXT(row, section, label, desc)            a text box over a string row (MS_NICK: net.nick, written as the browser's field did)
//   MS_SKIN(row, section, label, desc)            the skin: a picture and a button opening the kit's picture list (the slot's button page)
//   MS_COLOUR(row, section, label, desc)          the name colour's preset combo: sets nothing, its value is read off the config row
//   MS_COLOUR_TEXT(row, section, label, desc)     the name colour as #RRGGBB, the config row's only writer; the pair stay in step
//   MS_FONT(row, role, section, desc)             a combo over a ui.font.<role> row; the label is the role's own
// `label` and `desc` are catalogue msgids (L10N_MARK); a row that takes effect only at the next launch says so in its desc. The
// game's Reset sends every row to its default EXCEPT the text rows, the skin and colour of Multiplayer: Profile, the nameplate
// Custom rows (MS_CHECK_KEPT, MS_FAILCLOSED_KEPT) and the host's rules: Reset asks no confirmation, so what was chosen stays.

MS_SECTION(kProfile, L10N_MARK_C("settings section", "Multiplayer: Profile"))
MS_NICK(net_nick, kProfile, L10N_MARK("Your name"),
        L10N_MARK("The name other players see. It applies the next time you join or host a game. Reset keeps your name."))
MS_SKIN(player_skin, kProfile, L10N_MARK("Skin"),
        L10N_MARK("How other players see you. Its picture is drawn from the skin itself when this section opens and kept in the "
                  "game folder; a skin with no picture yet shows its name. The skin changes when you press Apply. Reset keeps "
                  "your skin."))
MS_COLOUR(nick_color, kProfile, L10N_MARK("Name colour"),
          L10N_MARK("Colours your name wherever it shows (nameplate, chat, player list) for every other player, including "
                    "players who join later. Default leaves each place its own colour. Reset keeps your colour."))
MS_COLOUR_TEXT(nick_color, kProfile, L10N_MARK("Name colour, exact (#RRGGBB)"),
               L10N_MARK("The colour as six hex digits, such as #FF8900. Empty is Default. Picking a colour above fills this in."))
MS_CHECK(net_show_my_name, kProfile, L10N_MARK("Show my name in server lists and search"),
         L10N_MARK("Lets the server list show your name beside the server you are in, and a name search find it. The "
                   "server's own setting still applies: your name shows only when both allow it. It is sent when you "
                   "join, so a change applies from your next join."))

MS_SECTION(kConnection, L10N_MARK_C("settings section", "Multiplayer: Connection"))
MS_CHECK(net_online_services, kConnection, L10N_MARK("Online services"),
         L10N_MARK("When on, Multivoid contacts its server list for public games and for update and credits checks, and its relay for "
                   "joining across the internet without port forwarding. It lists your hosted game; a game you hide still registers your address, "
                   "the game's name and version, and how many are playing (no player names). When off, no new "
                   "contact starts: play on your own network, with Join by IP, or over a VPN LAN such as Radmin. A game "
                   "already in progress keeps its connections until it ends."))
MS_FAILCLOSED(net_ice, kConnection, L10N_MARK("Your address"),
              L10N_MARK("Always use the relay keeps your address from the host and the other players when you JOIN: "
                        "everything goes through the relay. The server list and the relay still see it, as any internet "
                        "server does. Open-port games cannot be joined this way, and an Open port game you host shows "
                        "your address to whoever joins. It applies to your next connection."),
              OptionsRoute)
MS_TEXT(net_master_custom, kConnection, L10N_MARK("Custom server list"),
        L10N_MARK("The address of your own server list, as host:port. It applies the next time you start the game. "
                  "Reset keeps this address."))

// A host's rules of the game: MS_SERVER_CHECK / _ENUM / _METRES / _PICK / _TEXT (row, section[, options]) are the labelled
// server rows of the registry, each in the section of its own subject: label and description are the registry's own, and a
// change is written as /set writes it. ENUM is a combo over an enum row (a fail-closed one too), METRES a combo of distances
// over a float row (its token is centimetres), PICK a combo over a string row (the host reads its own choice, not the
// session's), TEXT a text box.
MS_SECTION(kHosting, L10N_MARK_C("settings section", "Multiplayer: Hosting"))
MS_SERVER_ENUM(net_max_players, kHosting, OptionsPlayerLimit)
MS_SERVER_TEXT(net_description, kHosting)
MS_SERVER_CHECK(net_list_names, kHosting)
MS_SERVER_CHECK(net_allow_other_builds, kHosting)

MS_SECTION(kCoopRules, L10N_MARK_C("settings section", "Multiplayer: Co-op rules"))
MS_SERVER_ENUM(net_allow_player_cheats, kCoopRules, OptionsCheats)
MS_SERVER_ENUM(world_sleep_speedup, kCoopRules, OptionsSleep)
MS_SERVER_CHECK(net_hunger_shared, kCoopRules)
MS_SERVER_PICK(world_holidays, kCoopRules, OptionsHolidays)
MS_SERVER_CHECK(world_backrooms, kCoopRules)
MS_SERVER_CHECK(world_ragdoll_plush, kCoopRules)

MS_SECTION(kContent, L10N_MARK_C("settings section", "Multiplayer: Custom content"))
MS_FAILCLOSED(content_custom, kContent, L10N_MARK("Custom content from servers"),
              L10N_MARK("Pictures and printed models that a server's host made. Ask lists what the server offers when you "
                        "join, and nothing downloads before you choose. The host always sees its own content."),
              OptionsContent)

MS_SECTION(kVoice, L10N_MARK_C("settings section", "Multiplayer: Voice chat"))
MS_CHECK(voice_enabled, kVoice, L10N_MARK("Voice chat"),
         L10N_MARK("Turns voice chat on or off. It applies the next time you start the game."))
MS_FLOAT(voice_volume, kVoice, L10N_MARK("Voice volume"),
         L10N_MARK("How loud other players' voices are."), 0.0, 3.0, 2)
MS_ENUM(voice_mode, kVoice, L10N_MARK("Talk mode"),
        L10N_MARK("Push to talk: hold your talk key to be heard. Open mic: you are heard whenever you are louder than the "
                  "activation level."),
        OptionsTalkMode)
MS_FLOAT(voice_threshold_db, kVoice, L10N_MARK("Voice activation level"),
         L10N_MARK("In Open mic, speech louder than this level is sent. Set it just above the noise in your room."),
         -100.0, 0.0, 0)
MS_PICK(voice_mic_device, kVoice, L10N_MARK("Microphone"),
        L10N_MARK("The microphone your voice is taken from. System default follows Windows."), OptionsMicrophones)
MS_FLOAT(voice_mic_gain_db, kVoice, L10N_MARK("Microphone boost"),
         L10N_MARK("Makes your microphone louder or quieter, in decibels."), -40.0, 24.0, 0)
MS_PICK(voice_output_device, kVoice, L10N_MARK("Speakers"),
        L10N_MARK("The device other players' voices play on. It is used only while voices do not play through the game's "
                  "sound."),
        OptionsSpeakers)
MS_SERVER_METRES(voice_distance_cm, kVoice, OptionsRange)
MS_CHECK(voice_through_game, kVoice, L10N_MARK("Play voices through the game's sound"),
         L10N_MARK("Mainly for the in-game video camera: with this on, the camera records other players' voices, and each "
                   "voice comes from where its player stands. Turn it off to play voices on a separate device."))

MS_SECTION(kInterface, L10N_MARK_C("settings section", "Multiplayer: Interface"))
MS_CHECK(ui_events_as_popups, kInterface, L10N_MARK("Show player events as popups"),
         L10N_MARK("Shows joins, leaves, the host's notices and the game's refusals of your own actions as the game's own "
                   "popups. Off: they appear in the chat instead."))
MS_CHECK(ui_chat_peer_actions, kInterface, L10N_MARK("Show other players' actions"),
         L10N_MARK("Shows a line when another player does a shared action, such as deleting an email. It is a popup, or a chat "
                   "line when Show player events as popups is off."))
MS_CHECK(ui_chat_skin_changes, kInterface, L10N_MARK("Show skin changes"),
         L10N_MARK("Shows a line when another player changes their skin. It is a popup, or a chat line when Show player "
                   "events as popups is off. The host can also turn these lines off for everyone."))
MS_CHECK(ui_netstats, kInterface, L10N_MARK("Show network stats"),
         L10N_MARK("While you are connected to other players, shows your ping and how much data the game sends and "
                   "receives, in the lower right corner."))
MS_PICK(ui_language, kInterface, L10N_MARK("Mod language"),
        L10N_MARK("The language of the mod's own text. Automatic follows your Windows display language. It applies the next "
                  "time you start the game."),
        OptionsLanguage)
MS_CHECK(multiplayer_menu_off, kInterface, L10N_MARK("Hide Join a game in the main menu"),
         L10N_MARK("Takes our line off the main menu. Hosting from Start game and the Players page stay. Untick it to join a "
                   "game."))
MS_CHECK(ui_hide_thanks, kInterface, L10N_MARK("Hide the thanks list in the main menu"),
         L10N_MARK("Takes the list of people behind Multivoid off the main menu."))
MS_FLOAT(ui_scale, kInterface, L10N_MARK("Mod interface size"),
         L10N_MARK("Makes the mod's own menus, chat and nameplates bigger or smaller, on top of the automatic scale for your "
                   "screen."),
         0.75, 1.75, 2)
MS_FONT(ui_font_menu, 0, kInterface, L10N_MARK("The font of the mod's menus and panels."))
MS_FONT(ui_font_chat, 1, kInterface, L10N_MARK("The font of the chat."))

MS_SECTION(kNameplates, L10N_MARK_C("settings section", "Multiplayer: Nameplates"))
MS_FAILCLOSED(ui_plate_preset, kNameplates, L10N_MARK("Style"),
              L10N_MARK("What the floating plate over another player shows, on your screen only. Minimal is the name, and the "
                        "health once they are hurt. Custom lets you choose each part below; Copy to Custom starts it from the "
                        "style shown."),
              OptionsPlatePreset)
MS_FAILCLOSED_KEPT(ui_plate_name_font, kNameplates, L10N_MARK("Name font"),
                   L10N_MARK("The face of the name: the game's menu font, or the terminal font of its on-screen display. "
                             "Open while the style is Custom."),
                   OptionsPlateNameFont)
MS_FAILCLOSED_KEPT(ui_plate_name_colour, kNameplates, L10N_MARK("Name colour"),
                   L10N_MARK("The colour of the name: the one that player picked, or plain white. Open while the style is "
                             "Custom."),
                   OptionsPlateNameColour)
MS_CHECK_KEPT(ui_plate_ping, kNameplates, L10N_MARK("Show ping"),
              L10N_MARK("Shows the player's ping after the name. Open while the style is Custom."))
MS_FAILCLOSED_KEPT(ui_plate_health, kNameplates, L10N_MARK("Health"),
                   L10N_MARK("How the player's health shows: not at all, a number, a number only once they are hurt, ten "
                             "sticks, or a framed bar. Open while the style is Custom."),
                   OptionsPlateHealth)
MS_FAILCLOSED_KEPT(ui_plate_health_place, kNameplates, L10N_MARK("Health position"),
                   L10N_MARK("Where the health shows: on its own line above the name or below it, on its own line under the "
                             "hunger and sleep row, or in that row with a heart (a number only: sticks and the bar are too "
                             "wide and stay below the name). Open while the style is Custom."),
                   OptionsPlateHealthPlace)
MS_FAILCLOSED_KEPT(ui_plate_health_colours, kNameplates, L10N_MARK("Health colours"),
                   L10N_MARK("The colours of the health: white turning orange and red as it falls, the red of the game's own "
                             "health text, or green turning yellow and red. Open while the style is Custom."),
                   OptionsPlateHealthColours)
MS_CHECK_KEPT(ui_plate_hunger, kNameplates, L10N_MARK("Show hunger"),
              L10N_MARK("Shows how fed the player is, with the game's hunger icon. Open while the style is Custom."))
MS_CHECK_KEPT(ui_plate_sleep, kNameplates, L10N_MARK("Show sleep"),
              L10N_MARK("Shows how rested the player is, with the game's stamina icon. Open while the style is Custom."))
MS_CHECK_KEPT(ui_plate_voice, kNameplates, L10N_MARK("Voice icon"),
              L10N_MARK("Shows a microphone mark after the name while the player is heard, and a crossed one while they are "
                        "muted. Open while the style is Custom."))
MS_CHECK_KEPT(ui_plate_bubble, kNameplates, L10N_MARK("Chat bubble"),
              L10N_MARK("Shows what the player says in chat as a bubble over the plate. Open while the style is Custom."))
MS_FAILCLOSED_KEPT(ui_plate_backdrop, kNameplates, L10N_MARK("Backdrop"),
                   L10N_MARK("A dark box behind the whole plate, so it reads against bright ground. Open while the style is "
                             "Custom."),
                   OptionsPlateBackdrop)
MS_CHECK(nameplate, kNameplates, L10N_MARK("Show my name above my head"),
         L10N_MARK("Off: other players no longer see the floating name and health over your head, including players who "
                   "join later."))
