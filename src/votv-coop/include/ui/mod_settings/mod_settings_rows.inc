// ui/mod_settings/mod_settings_rows.inc -- the TABLE of the mod's own settings inside the game's Settings screen: one line per row,
// in the order the screen shows them, grouped by the section lines. Included by mod_settings_rows.cpp (the table) and by
// mod_settings_detail.h (the counts) under their own macro definitions.
//   MS_SECTION(id, header)                        a section: its header text, a name of the SectionId enum
//   MS_CHECK(row, section, label, desc)           a checkbox over a flag row
//   MS_FLOAT(row, section, label, desc, lo, hi, decimals)   a float slider; lo..hi is the slider's range, the row's own clamps
//   MS_ENUM(row, section, label, desc, options)   a combo over an enum row; `options` fills the (token, label) list
//   MS_FAILCLOSED / MS_PICK                       the same over a fail-closed enum row / a free-string row with a list
//   MS_TEXT(row, section, label, desc)            a text box over a string row
//   MS_NICK(row, section, label, desc)            a text box over net.nick, written as the browser's name field wrote it
//   MS_FONT(row, role, section, desc)             a combo over a ui.font.<role> row; the label is the role's own
// `label` and `desc` are catalogue msgids (L10N_MARK); a row that takes effect only at the next launch says so in its desc.
// The game's Reset sends every row to its default EXCEPT the text rows (MS_TEXT, MS_NICK): a name and an address are what the
// player typed, and the game's Reset asks no confirmation, so those rows keep their value and say so in their desc.

MS_SECTION(kMultiplayer, L10N_MARK_C("settings section", "Multiplayer"))
MS_NICK(net_nick, kMultiplayer, L10N_MARK("Your name"),
        L10N_MARK("The name other players see. It applies the next time you join or host a game. Reset keeps your name."))
MS_CHECK(ui_chat_peer_actions, kMultiplayer, L10N_MARK("Show other players' actions in chat"),
         L10N_MARK("Shows a chat line when another player does a shared action, such as deleting an email."))
MS_CHECK(ui_chat_skin_changes, kMultiplayer, L10N_MARK("Show skin changes in chat"),
         L10N_MARK("Shows a chat line when another player changes their skin. The host can also turn these lines off for "
                   "everyone."))
MS_FAILCLOSED(content_custom, kMultiplayer, L10N_MARK("Custom content from servers"),
              L10N_MARK("Pictures and printed models that a server's host made. Ask lists what the server offers when you "
                        "join, and nothing downloads before you choose. The host always sees its own content."),
              OptionsContent)
MS_TEXT(net_master_custom, kMultiplayer, L10N_MARK("Custom server list"),
        L10N_MARK("The address of your own server list, as host:port. It applies the next time you start the game. "
                  "Reset keeps this address."))
MS_FAILCLOSED(net_ice, kMultiplayer, L10N_MARK("Your address"),
              L10N_MARK("Always use the relay keeps your address from the host and the other players when you JOIN: "
                        "everything goes through the relay. The server list and the relay still see it, as any internet "
                        "server does. Open-port games cannot be joined this way, and an Open port game you host shows "
                        "your address to whoever joins. It applies to your next connection."),
              OptionsRoute)
MS_CHECK(multiplayer_menu_off, kMultiplayer, L10N_MARK("Hide the Multiplayer menu button"),
         L10N_MARK("Takes the Multiplayer button off the main menu. It applies the next time you start the game."))
MS_PICK(ui_language, kMultiplayer, L10N_MARK("Mod language"),
        L10N_MARK("The language of the mod's own text. Automatic follows your Windows display language. It applies the next "
                  "time you start the game."),
        OptionsLanguage)

MS_SECTION(kVoice, L10N_MARK_C("settings section", "Voice chat"))
MS_CHECK(voice_enabled, kVoice, L10N_MARK("Voice chat"),
         L10N_MARK("Turns voice chat on or off. It applies the next time you start the game."))
MS_ENUM(voice_mode, kVoice, L10N_MARK("Talk mode"),
        L10N_MARK("Push to talk: hold your talk key to be heard. Open mic: you are heard whenever you are louder than the "
                  "activation level."),
        OptionsTalkMode)
MS_FLOAT(voice_threshold_db, kVoice, L10N_MARK("Voice activation level"),
         L10N_MARK("In Open mic, speech louder than this level is sent. Set it just above the noise in your room."),
         -100.0, 0.0, 0)
MS_FLOAT(voice_mic_gain_db, kVoice, L10N_MARK("Microphone boost"),
         L10N_MARK("Makes your microphone louder or quieter, in decibels."), -40.0, 24.0, 0)
MS_FLOAT(voice_volume, kVoice, L10N_MARK("Voice volume"),
         L10N_MARK("How loud other players' voices are."), 0.0, 3.0, 2)
MS_PICK(voice_mic_device, kVoice, L10N_MARK("Microphone"),
        L10N_MARK("The microphone your voice is taken from. System default follows Windows."), OptionsMicrophones)
MS_PICK(voice_output_device, kVoice, L10N_MARK("Speakers"),
        L10N_MARK("The device other players' voices play on. It is used only while voices do not play through the game's "
                  "sound."),
        OptionsSpeakers)
MS_CHECK(voice_through_game, kVoice, L10N_MARK("Play voices through the game's sound"),
         L10N_MARK("Mainly for the in-game video camera: with this on, the camera records other players' voices, and each "
                   "voice comes from where its player stands. Turn it off to play voices on a separate device."))

MS_SECTION(kInterface, L10N_MARK_C("settings section", "Multiplayer interface"))
MS_CHECK(nameplate, kInterface, L10N_MARK("Show my nameplate to other players"),
         L10N_MARK("Off: other players no longer see the floating name and health bar over your head, including players who "
                   "join later."))
MS_FLOAT(ui_scale, kInterface, L10N_MARK("Mod interface size"),
         L10N_MARK("Makes the mod's own menus, chat and nameplates bigger or smaller, on top of the automatic scale for your "
                   "screen."),
         0.75, 1.75, 2)
MS_CHECK(ui_netstats, kInterface, L10N_MARK("Show network stats"),
         L10N_MARK("Shows a small box with the connection's ping and packet counts."))
MS_FONT(ui_font_menu, 0, kInterface, L10N_MARK("The font of the mod's menus and panels."))
MS_FONT(ui_font_chat, 1, kInterface, L10N_MARK("The font of the chat."))
MS_FONT(ui_font_net, 2, kInterface, L10N_MARK("The font of the network stats box."))
MS_FONT(ui_font_nameplate, 3, kInterface, L10N_MARK("The font of the nameplates over players."))
MS_FONT(ui_font_toast, 4, kInterface, L10N_MARK("The font of the pop-up notices."))
