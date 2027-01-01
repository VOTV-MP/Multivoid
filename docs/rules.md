# Who decides what: server rules, host settings, player choices

Every setting in Multivoid answers two questions: who may change it, and what its effect reaches.
The two answers sort every setting into one of four kinds. This page lists them, says where each one
is changed, and says what a player who joins someone else's game sees. Every row below comes from the
mod's settings table (`src/votv-coop/include/coop/config/config_registry_rows.inc`); a setting that
is not in that table is not covered here. Developer-only rows are left out.

| Kind | Who changes it | What it reaches | Rows |
|---|---|---|---|
| Server rule | the host | everyone in the session, the same for all | 13 |
| Host setting | the host | the host's own machine and who may get in | 16 |
| Your player choices | each player, for their own player | what other players see or hear of you | 9 |
| Your own machine | each player | only your own screen, sound, input and connection | 69 |

A value is sorted by its effect, not by the screen it sits on. The key you press to talk reaches
nobody else, so it is yours alone. The voice you send reaches everyone, so how it is sent is a player
choice.

## Server rule

The host changes it, and it holds for every player in the session. The host's value is sent to each
player.

| Setting | ini key | What it does |
|---|---|---|
| Voice range | `voice.distance_cm` | How far a voice carries, in centimetres (4800 is 48 m). 0 means no limit. |
| Walls muffle voices | `voice.walls` | On, the default, a voice behind a wall, a floor or a closed door is quieter and duller, and an open doorway lets it through. The radio is not affected. `[V]` for one wall and a door, else `[?]` |
| Radio reaches everyone | `voice.radio_reach_all` | On, the default, the radio key is heard by every player at any distance, over static, but not to or from the backrooms. Off, it carries only as far as Voice range, like a normal voice, with no static. `[?]` |
| Radio needs a walkie-talkie | `voice.radio_walkie` | On, the default, the radio works only for a player with a walkie-talkie switched on (the shop sells it, 50 points) and a charge in its battery, whose voice then goes on the air, opened by their own talk mode, and for nobody while the radio tower is broken. The further from the tower, the more static; past the map's fence nothing else is heard. Off, the radio key works for everyone. `[?]` |
| Strange things on the radio | `voice.radio_haunts` | On, the default, a walkie-talkie rarely plays what nobody is saying now, an old phrase of a friend's among it. Voices are kept for that in memory only, until the game ends, and never those of a player who set their own "Don't repeat my voice" (`voice.no_echo`). Off, nothing is kept and nothing plays. `[?]` |
| Tell everyone when someone joins or leaves | `chat.joins` | Whether players see the lines of others connecting, joining and leaving. Off, nobody sees them, the host included. |
| Tell everyone about skin changes | `chat.skin_changes` | Whether the game announces when a player changes their skin. Off, the default, nobody sees those lines. |
| Tell everyone about emails and signals | `chat.shared_work` | Whether players see the lines of a deleted email or a caught signal; the lines name the player, never the email's subject or the signal. Off, nobody sees them, the host included. |
| Tell everyone when the host sleeps or saves | `chat.host_rest` | Whether players see the lines of the host sleeping or saving. Off, nobody sees them, the host included; a save that failed is always told. |
| Tell everyone when a player uses cheats | `chat.player_cheats` | Whether the other players are told who spawned what, added points or started an event. Off, the default, only the host is told. Nobody is told of their own cheats, and the host's are not announced. `[?]` |
| Allow the backrooms | `world.backrooms` | Whether a clip through the world takes a player to the backrooms and the two secret maps. Off, the clip does nothing for anyone. |
| Doubles | `world.doubles` | On, the default, a player rarely sees a friend far off who is somewhere else; the radio is the way to find out. Only with two or more players. `[?]` |
| Holidays | `world.holidays` | The holidays the world is in: `auto` (by the host's date), `none`, or a list of `halloween`, `christmas`, `easter`, `april1st`. Joiners take the set the host's world came to whatever their own date is; a change is told in chat like the other rules. `[?]` |
| Slower hunger in larger groups | `net.hunger_shared` | Each player gets hungry more slowly the more players are in the game. Off by default. |
| Time speeds up while sleeping | `world.sleep_speedup` | Whose sleep speeds the world up: `host` (only the host's), `everyone` (only while every player sleeps) or `never`. |
| Fallen players look like the plush Kel | `world.ragdoll_plush` | Off, a fallen player falls in their own body. On, as the plush Kel of single player. |
| Cheats | `net.cheats` | Items, money, creatures, events and the free camera, in one menu (F1 by default): for the host alone; the players by the next row. Off by default, for a player alone too. Off, the menu's and the camera's keys in a world are the game's and no cheat works for anyone; the Sandbox game's own menu stays. `[?]` |
| Let players use cheats | `net.allow_player_cheats` | Whether players may open the Sandbox menu and use the cheat tools (items, creatures, points, safe events). `by_mode`, the default: the Sandbox menu in Sandbox games, nothing elsewhere. `yes`: both, in every mode. `no`: neither. The host's answer for one player wins. The host runs and logs each use of the cheat tools. A creature a player with the cheat tools spawns, from either spawn menu or the spawn tool, is made by the host where the player aimed; at most 16 of the players' creatures are alive at once. `[?]` |

"Cheats" is asked before anyone's right (`coop/cheats/world_cheats`), for the host and for a player alone as for a
session. Off, the cheat menu's key (F1) and the free camera's (Home) stay the game's in a world and their lines leave
the Binds screen, the host's own tools refuse, `/tp` answers "Cheats are off in this
game.", the spawn menu switch, event keys and developer readouts let go, and a player's requests are refused but for the
one item the Sandbox menu gives in a Sandbox game. A guest takes the host's value alone, never his own file, and reads
"Cheats are on in this game: for the host, and for the players the host allows." once when his join is over. A guest who may use them reads "You may use cheats in this
game. Press F1." (the cheat menu's key as that player has it; where a press of it does not open the menu, the line names
no key) after that line, or when the host gives him the right later, and "You may no longer use cheats in this game."
when the host takes it while cheats stay on. **I am stuck** (one's own row on the pause menu's Players page), `/tphere`
and `/cremate` are not cheats and stay. `[?]`

## Host setting

The host alone decides these. They shape how the host's machine runs and who may join, not the rules
the players live by.

| Setting | ini key | What it does |
|---|---|---|
| Allow other mod builds | `net.allow_other_builds` | Lets players whose Multivoid build differs from the server's join. Applies to the next joins. |
| Player limit | `net.max_players` | How many players the server seats, the host included. 4 by default. A lower number never removes anyone. |
| Show the players of my game in the list | `net.list_names` | Whether the server list shows who is playing. A password-locked server never shows names. |
| Server description | `net.description` | A few words shown in the server list, up to 240 bytes. |
| Port (UDP) | `net.port` | The UDP port a port forwarding host listens on, and the one to forward in the router. Applies to the next game you host. |
| Relay location | `net.relay` | The relay your game uses when players cannot connect directly, for everyone in it: `auto` (the one with the lowest ping to you, the default), `us` (USA) or `eu` (Europe). Only for games hosted with NAT traversal / relay; if the chosen relay is missing or does not answer, `auto` is used. Applies to the next game you host. |
| Password (Host this game window) | `net.lobby_password` | The password of the sessions you host. Empty, or nothing but spaces, means nobody is asked for one. While you host, **Change** on the pause menu's Players page changes it for the next player who joins; players already in the game stay, and the next game you host starts with it. |
| Session name (Host this game window) | `net.lobby_name` | The name the server list shows for the sessions you host. Empty means your display name plus 's game, or Multivoid game with Show my name in server lists off. `[?]` |
| Show in the server browser (Host this game window) | `net.lobby_listed` | Whether a game you host shows in the server browser. A game that is not shown is found by its join code only: it still registers your IP, the game's name and version, and how many are playing (not who) with the server list. |
| Connection type (Multiplayer: Connection) | `net.lobby_hosting` | `auto` (NAT traversal / relay), with no port to open: friends reach you through NAT (ICE), or through the TURN relay when that fails; or `direct` (Port forwarding (UDP)), where they connect to your IP through a port you forward. Applies to the next game you host. |
| (no label; set for you) | `net.server` | The name of the server this install hosts. It is made from your nickname the first time you host. |
| (no label; test launches only) | `net.topology` | Read only by test launches. Hosting from the Host this game window follows Connection type, so setting it in the file changes nothing. |
| (no label; ini only) | `net.connect_cap` | How many connections one address may open per window before it is refused. 0 means no cap. |
| (no label; ini only) | `net.connect_window_s` | The length of that window, in seconds. |
| (no label; ini only) | `net.reliable_burst` | How many messages one player may send at once. |
| (no label; ini only) | `net.reliable_rate` | How many messages a second one player may send over time. A player past both is disconnected. |

Allow other mod builds and Player limit are the host values that are also sent to joiners; a joiner does not see the host's rows in Settings.
"ini only" means the setting lives in `multivoid.ini`, in the [mod's folder](install.md#your-files), and has no page.

## Your player choices

These are yours, because they are about you. They reach other people, so some are limited by the host.

| Setting (as in Settings) | ini key | What it does | Limit today |
|---|---|---|---|
| Your name | `net.nick` | The name other players see. A change shows for everyone at once. | The host checks it and gives each player a unique name. A muted player's new name waits for the mute's end. |
| Skin | `player_skin` | How other players see you. | The host checks the skin name. |
| Name colour | `nick_color` | Colours your name for every other player. | None. Removing a player is the host's tool. |
| Show my name above my head | `nameplate` | Off, other players do not see your floating name and health bar. | The host can deny one player (`multivoid.plate.hide`, allowed by default): their name then shows, and they are told. |
| Show my name in server lists | `net.show_my_name` | Whether the server list and name search may show your name. | Your name shows only when this and the host's Show the players of my game in the list both allow it. |
| Voice chat | `voice.enabled` | Turns your voice chat on or off, from when you next join or host. | The host can mute one player: nobody then hears them or reads their chat, sees a new name of theirs, or reads a line of theirs at the SAT console unless every word of it is the game's own. |
| Talk mode | `voice.mode` | Push to talk or open mic. | The same mute. |
| Microphone gain (dB) | `voice.mic_gain_db` | How loud your microphone is before it is sent. | The same mute. |
| Echo cancellation | `voice.echo_cancellation` | Off, the default. On, it takes the game's own sound out of your microphone, for those on speakers. It works while 3D voice through the game's audio is on. `[?]` | The same mute. |
| Noise suppression | `voice.noise_suppression` | On, the default, it takes fans, keyboard clicks and hum out of your microphone. It is made for speech: music is removed too. `[?]` | The same mute. |

## Your own machine

Only you see the effect. Examples: Chat text size, Mod language, Volume of other players,
Microphone, Output device, Voice activation threshold (dB), Custom content from servers, Route (ICE), Tell me
about skin changes, and the voice keys and the ping key in the game's own key bindings. The rest of this kind changes
only your own screen, sound, input or connection; some of it lives only in `multivoid.ini`. These
rows are not listed one by one here.

## Fixed rules

No setting changes these.

- The repeater toy takes only the voice of the player who presses it, only what their voice chat sends, and keeps a
  recording on that player's computer: at most 60 seconds, gone when they leave. A player the host has muted can neither
  record, stream nor be played. A host with no guests has the game's toy unchanged, except that a toy still holding a
  recording made with guests keeps play and clear for it `[?]`.

## The chat's channels

Who hears what players write is a server rule too, but no line of the config: it is kept in the hosted server's
`chat.json`, so `/set` does not know it and no right opens it to a guest. The host picks it in Settings >
Multiplayer: Co-op rules > **Chat**, and it is written at the game's Apply; while hosting it takes effect at once for
everyone. The choices:

- **One for everyone** (the default): one channel that everyone hears.
- **Nearby, and everyone with !**: a plain line is heard by the players nearby, a line that starts with `!` by everyone.
- **Role play**: nearby talk, `!` for everyone, and an out-of-character tab.
- **Russian and English**: two channels everyone hears, one tab each.
- **Your own**: the host's own channels.

The row's description says who hears each channel of the choice shown. `[?]`

## What a joiner sees

- **Server rules.** While you are joined, a server rule takes the host's value, whatever your own
  file says. Your own value comes back when you leave. You cannot change a server rule from a joined
  game unless the host trusts you with it: without that right Settings > Multiplayer: Hosting, Multiplayer: Co-op
  rules, Voice range and Radio reaches everyone are not shown to you while you are joined, and come back when you
  leave. With "Change the co-op rules" the co-op rules show in your Settings and Apply changes them for this game;
  "Turn cheats on and off" does the same for the two cheat rows. `[?]` The World rules button on the pause
  menu's Players page lists the server rules with the host's values, Voice range among them `[V]`. The cheat tools show up as the Items, Economy and Events pages under Player
  tools for a player the host gives them to.
- **Host settings.** They are the host's alone and joiners do not see them, except Allow other mod builds
  and Player limit.
- **Player choices.** They are yours. The host checks a name and a skin when you join, and can remove
  a player; the table above says which rows have a limit today.
- **The game's own rules.** The rules in the save's game settings travel with the save, so you play
  under the host's. The World rules button on the pause menu's Players page shows them, read only `[V]`.

## Where they live

- **Settings** (the game's own screen, from the main menu or the pause menu), the mod's sections,
  on the page behind its Multiplayer button, each headed with its name `[?]`:
  - Profile: your name, skin, name colour, whether your own name shows above your head, and whether server
    lists show your name. `[?]`
  - Connection: Master server and relay, Route (ICE), Connection type, Custom master server.
  - Hosting (the host's): Player limit, Server description, Port (UDP), Relay location, Show the players of my game in the
    list, Allow other mod builds.
  - Co-op rules (the host's): Cheats, Let players use cheats (shown while Cheats is on, and in a loaded Sandbox
    game `[?]`), Time speeds up while sleeping, Slower hunger in larger groups, Holidays, Allow the backrooms, Fallen
    players look like the plush Kel.
  - Custom content: what you take of a host's pictures, printed models and player skin.
  - Voice chat: voice chat on or off, the other players' volume, talk mode, activation threshold, the microphone and its
    gain, the output device, Voice range and Radio reaches everyone (the host's), and 3D voice through the game's audio.
  - Interface: network stats, language, the two Hide rows and the chat's text size.
  - Messages: where each kind of system line shows (popup, chat or not at all), and the host's switches for
    joining, skins, emails and signals, sleeping and saving, and telling everyone about cheats. The two lines about
    players' cheats stand where the guests' cheat line of Co-op rules does `[?]`.
  - Nameplates: the style of the plate over another player (or none at all), its parts and size. `[?]` "Away" is
    the word for a player whose screen is not at the game, and the away mark on a plate says it: their pause
    menu (or a screen opened from it) has been up, or the game window has not been in front, for 3 seconds
    without a break. It does not say that nobody sits there; the laptop, a desk, the chat bar, sleep and death
    are not away. `[?]`
  - Help: the other mods running beside Multivoid, and a button that opens the folder with the
    settings file. `[?]`
- **The game's Reset all keeps** what you chose for Show my name above my head, Show my name in server lists,
  Master server and relay, Route (ICE) and Voice chat. `[?]`
- **The host's rows** (Hosting, Co-op rules, Voice range and Radio reaches everyone) are for the host: a change is Applied
  with the game's Apply and the game's Reset all leaves them as they are. A joiner sees none of them, except the
  co-op rules when the host trusts him with them, headed with the host's name; a rule outside Multiplayer: Co-op
  rules then reads "(for everyone)". A row he moved says what it is now when somebody else changes it. `[?]`
  Every server rule and host setting with a label can be typed in chat as `/set <key> <value>` and `/reset <key>`; a
  friend given `multivoid.set` may change the co-op rules for the running game, and one given
  `multivoid.set.cheats` the cheat switches (a `multivoid.*` wildcard does not give it, and only the host writes a new
  yes for it), never the host's file or the host's own settings. A friend's change is told to everyone under his name. Most changes apply to the session
  at once (a few, such as Allow other mod builds, from the next join); the host's own are kept as his own value
  for the games he hosts next. `[?]`
- **The Host this game window**, from the Host this game bar on the game's Start game screen with a save
  picked: Session name, Password and Show in the server browser, chosen
  before the game's own Play runs.
- **World rules**, on the pause menu's Players page: every server rule with a label, at the host's value, read only `[V]`,
  and a **Chat** line for the chat's channels `[?]`.

## Example: voice range

The host sets Voice range to 30 m in Settings > Multiplayer: Voice chat. Every player now hears others by that range,
each on their own machine, and a joiner reads it under Co-op rules in the World rules window. A joiner
cannot change it, and the value they had in their own file comes back when they leave. What stays
theirs: Talk mode and Microphone gain (dB) are their player choices, and Microphone, Voice activation
threshold (dB) and Volume of other players stay on their own machine.
