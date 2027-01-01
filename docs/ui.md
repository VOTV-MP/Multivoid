# The user interface

## Purpose

Everything the mod draws: the Join a game button, the Host this game bar on the game's own Start game, and the native
screens behind them (the server browser, the Host this game window, the address and name entry), the loading and failure surfaces,
the version line on the main menu, the Tools window, the developer's object labels, the in-game HUD (nameplates,
chat), the pause menu's Players page, and the game's own notifications and what the mod does about them. The
game's widget style that the native screens must match is measured in
[votv-ui-style.md](votv-ui-style.md).

## How it works

### Native surfaces

Player-facing menus are native: hand-built Unreal widgets, constructed through reflection with
no Blueprint, no editor and no pak, added as children of the game's own menu switcher and shown
by writing the switcher's active index, exactly as the game shows its own sub-screens
(`ui/native_screen` is the kit: the measured palette, a framed box, a styled text block, a real
button cloned from a game donor). The HUD, the nameplates, the chat and the developer's object labels are widgets of
the game's UI too: the mod has no renderer of its own. `[?]`

### The main menu

One native button is injected into the game's main menu above NEW GAME, Join a game
(`ui/multiplayer_menu`); its click arrives as the button's own `OnClicked` call: the delegate entry
names the button and a widget function the game never dispatches, and one interceptor on that function
(`ue_wrap/engine/widget_click`) hands the call to the button's callback and cancels it, while any other
widget's call passes untouched. Join a game opens the native server browser (`ui/server_browser_native`), shaped like the game's Settings
window: 900x700, a title band, a top strip (the master tabs, a search box, Refresh), a table of 32 px
rows with a sortable header (`ui/server_browser_table`, the rows in the windowed list the Players page
shares, `ui/native_row_list`; a header click sorts, a second one reverses,
and the order moves only on a header click or Refresh), a 292 px pane at the right (`ui/server_browser_pane`:
About with the name, the day, the version and the host's description, then the folding Players and More info
sections, one open at a time; the players and the description come from the master's detail of the picked row,
asked for when it is picked; More info says whether the host's cheats are on, or that it did not say), an include row and a
footer (Back, Join by IP, Join by code, Turn on while Master server and relay are off `[?]`, the status line, Join). A row shows a lock mark, the name,
the word "cheats" while the host's cheats are on `[?]`, the players and the version, red with a "!" when it differs from ours, which always means the connect
will be refused. Search, the include boxes and the sort run on the whole list (up to 512) before the
table's 64-row cut. Typing in the search box narrows the list by server name; Enter on 3 to 20 characters
also asks the master which listed server has a player with that name (`coop/net/lobby_find`), and those
servers join the name matches. Five include boxes (No guests yet, Full, Locked, With cheats, Other versions) show or leave out
that class; the summary row between the table and the include row says how many are left out (one dim line:
the count and its age, or "Showing N of M" when the table cut), and the footer's status line shows a box's
explanation while the pointer is on it. They are remembered in `browser.include.no_guests`, `browser.include.full`,
`browser.include.locked`, `browser.include.cheats` and `browser.include.other_versions` (`ui/server_browser_filter`; all five
start checked), and "Other versions" stands for the Join gate's own test,
`session_manager::VersionMismatchTier`. A double click or Enter on a row joins it, Up and Down move the
pick, Esc goes back. Two tabs
at the left of the top strip, Public and Custom, pick which master's list it is, the chosen one
tinted; the
choice is remembered in the ini and is also where a hosted game is listed (`ui/server_browser_tabs`,
on the tab strip `ui/native_tabs`; [master-server.md](master-server.md)). The Custom tab with no address set
shows a notice in the list area and disables Join. When a master stops answering,
the status lines name it and point at the other tabs. The address
and the lobby password are typed in their own small windows rather than inline
(`ui/browser_input_screens`).

Hosting starts from the game's own Start game, which lists the save slots. Above the game's buttons sits one
full-width bar, Host this game (multiplayer) (`ui/host_bar`), put on the main menu's slot screen only, never on the
pause menu's. With no save picked it answers "Pick a save first". With one picked it opens the Host this game window
(`ui/host_session_settings`), a modal native surface (`ui/native_surface`) above the slot page, in the same window as the
dialogs (`ui/native_window_frame`: the scrim, the title band, the two buttons hanging below the frame, Back at the left and
Host at the right). It is built when the bar is clicked and released with a level travel. Its rows come from a shared kit
(`ui/native_screen_rows`: a settings row, a value button and a check drawn with the game's own checkbox textures).
Escape or Enter in a text box only leaves the box and keeps its text; with no box focused Escape is Back and Enter does
nothing, so only the Host button hosts:

- Session name, which the server list shows; empty means the player's name and "'s game", or "Multivoid game" with
  Show my name in server lists off `[?]`.
- Password: empty means anyone may join.
- Show in the server browser. Not listed is not unregistered: the game still registers your IP, the game's name and version, and how many are playing (not who) with the server list, so a friend with the join code can join `[?]`. With Master server and relay off nothing registers.
- Player limit and Connection type (NAT traversal / relay or Port forwarding (UDP)), each a drop-down in the look of the
  game's own. They open on the value Settings holds, and Host writes what was picked back to it; Back writes nothing.

Under them one box says who can join the game these answers make and how the connection is set up, naming the port to
forward for port forwarding; it follows every change. In amber it adds whether cheats are on and for whom, and the Co-op
rules the host changed from their defaults. A player who has chosen no nickname, colour or skin is told below the box where
they are set; Join a game shows the same line while no server is picked. The port itself is set in Settings, Multiplayer: Hosting.

Host first checks what would refuse the session (the substrate, the ICE policy, for port forwarding a UDP port another
program holds `[?]`) and shows it on the window's status
line with nothing started. Then it records a host intent (`coop/session/host_intent`) and runs the game's own Play.
The intent binds to that one load, and multiplayer starts once the world is up (`coop/session/host_start`); a plain
Play never carries an intent and is single player exactly as without the mod. Friends find a listed game in Join a
game, and join a port forwarding game by its IP. The answers are kept as `net.lobby_name`,
`net.lobby_password`, `net.lobby_listed` and `net.lobby_hosting`.

The top row of the game's own build labels gets one more native label: the mod's game target and
build, white as the game's own labels, amber when the master reports a newer release, and silent
while the master has no released record. The menu button is white, as the menu's own items are.

Under those labels the menu rolls the thanks list (`ui/thanks_roll`): the people the mod thanks.
It is built and moved as the game's own supporter list (`ui_patronList`) is, and keeps the quiet
look of the game's own credits text block (the one in the bottom-left corner): every line, the title
included, takes its font, line height, size, colour and shadow from that live widget at every build,
and the section colours of the file are ignored. Under the fixed title the window holds two columns
at a thin vertical line, the left one right-justified and the right one left-justified. The sections
of the file go to the two columns in turn, in the file's order, each as a `>` heading, its names
behind dashes and one blank line. A column holds one copy of its text and, under it, the same text
again until that has at least 12 lines. Both columns always roll, at 3 lines a second, once round
per copy, so the loop has no seam and a short column shows no hole. The window is 400 units wide,
inside the 500-unit canvas slot the game gives the roll's container; a name wider than its column is
cut. By the code a menu tick costs one desired-size read and one render translation per column, not
measured; in a world it is none, because the roll is a child of the menu.

The names are data, never code (`coop/thanks/thanks_list`). One text file,
`assets/thanks/thanks.txt`, is embedded in the build and also served by the master, so a name
is added or taken out by publishing the file, with no release. Nobody expires: a name stays for
as long as its line does. Two copies are weighed, the build's and what the master last said: the
higher `revision` wins and the master takes a tie, so a master left holding an old file cannot
take names away from a newer build. The cache in the mod's own folder (`multivoid_thanks.txt`) is
only a memo of the master's last word: it names the master it came from, a new answer replaces
it whatever its revision, and "no list" erases it, so a copy a master once served never outlives
that master's say. The fetch rides the browser's open beside the update check and never the
title screen. The master's text is untrusted: sizes, counts and the revision's length are capped,
a name that is not well-formed UTF-8 is dropped whole, controls, line separators and the
invisible and bidi-override codepoints are taken out, and the roll draws plain text blocks, so
markup in a name is drawn as written. `[RD]` the game keeps its own supporter list the same way, downloaded and
keyed by tier tag, one name per line.

### Joining, and when it fails

While a client joins, the menu's widgets are hidden, and from the press of Join to the finished
world one black cover with one panel is on screen (`ui/join_cover`, a native widget tree of the
cover kind of `ui/native_surface`, which is built again in each new world). The title names the
host; a line names the step (connecting, waiting for the host to save its world, downloading,
loading, receiving the host's changes); a bar shows the bytes or the objects where there are
numbers, and the seconds spent in the step where there are none; Cancel and Escape answer at
once, and our other hotkeys do nothing. The cover fades out when the host's snapshot has landed.
A join that ends early keeps it up until the main menu is on screen, or for a minute when the travel never arrives
(`coop/session/join_curtain_state`) [?]. When the host sends its world again to a player already in the game, the cover's
Cancel and Escape show the world and keep the player in the session `[V]` (two players, by Escape; Cancel runs the same code). A join that cannot be established shows a
"could not connect" modal over the reopened browser, and a session the host or the
transport ends after the join shows a "disconnected" one over the menu: one sentence, the
site's own words, and a stable code to paste into a report, listed in
[join.md](join.md); a cancel is silent (`ui/end_reason_dialog`). Its Report a bug button opens the report window with
the code and its sentence written in `[?]`. That window (`ui/bug_report_window`, also Settings > Multiplayer: Help >
Report a bug) saves a report file with your logs and your position in the world (whole metres) on this PC; nothing is
sent `[?]`. A boot-time install problem
(the game updated and the mod needs a new release) shows its own modal
(`ui/boot_warning_dialog`).

### The settings check

At boot the mod reads `multivoid.ini` against the settings it knows and rewrites nothing
(`coop/config/config_review`). When it finds something the player can act on, the main menu shows a
"Settings file" dialog naming it, with Tidy up turning the lines that are not in use into comments. The dialog
returns at a later start only when the findings differ from the ones the player last answered
(`ui/settings_check_dialog`). `[?]`

### Text from other players

A letter the process has not drawn before is rasterised when it is first drawn, so how much new alphabet a peer may
introduce is capped where text arrives rather than where it is drawn: three surfaces draw remote text, and a cap in one
would miss the other two (`coop/comms/novelty_ledger`). The cap bounds a rate, not what anyone may eventually write: the
budget keeps refilling. `[?]`

### The keys

The mod reads the game window's messages through one filter (`ui/window_filter`), and the keys it takes itself are
named in one place (`ui/mod_keys`). A keystroke typed into a text field of ours never also fires a game bind
(`coop/input/input_owner`). `[?]`

The mod has two menu keys (`ui/menu_key`), both F1 by default, and like the chat's (T) and the screenshot's (F12) each
can be changed in the game's Binds screen. In a world the cheat menu's opens and closes the Tools window, which is the
cheat menu: while the setting "Cheats" (`net.cheats`) is off, or for a player the window holds nothing for, the key is
the game's there. In the bare main menu the
server list's opens the server browser, and the same key or Escape closes it, also when the Multiplayer line is hidden.
Each is the game's in the other place, so the two may be one key. Anywhere else a press is left to the game: with the
pause menu up, under a dialog or window of the mod, during a join. The free camera has a key of its own
(`ui/camera_key`, Home), taken only with cheats on and the camera's right held. A press that would start a flight is
left to the game in those same places and where the game owns typed text; under the Tools window, and while the camera
flies, only a text field takes it. `[?]`

Each system line is of a kind, and each player chooses in Settings > Multiplayer: Messages (`ui.messages.*`) where each kind shows:
as the game's own popup, in the chat, or not at all; the answers and warnings cannot be hidden. By default a popup is about
this player (an answer to what they did, a changed rule, a thing they must know), and the chat is about the others: who
connects, joins and leaves, skins, emails and signals, the host sleeping or saving, cheats, and new custom content of the host's
that this player has not downloaded. In the chat each kind has a fixed
colour (`kKindColours` in `coop/notice/hint_queue.h`): orange refuses, green confirms, light blue is what the player has to
know, yellow is who comes and goes, purple is a cheat, grey is the rest; a player's own words stay as they are. `[?]` The lines
of a deleted email and a caught signal name only the player, so nobody reads a subject or a signal they have not met. The host's server settings
`chat.joins` (connecting, joining, leaving), `chat.skin_changes` (off by default; Ghezra/Multivoid issue 56), `chat.shared_work` (emails and
signals) and `chat.host_rest` (the host asleep or saving) silence their lines for everyone and win over a player's choice; a save
that failed, a changed rule and the answers are not his to silence. `[?]`
A player's cheats are told to the host a run at a time (a held button is one line); with `chat.player_cheats` on, off by default,
the other players are told too, never the one who cheated. Its switch and each player's place for that line stand where the
row "Let players use cheats" does: while "Cheats" is on, and in a loaded Sandbox game. `[?]`
As popups, a burst of joins is one row and at most three stand at once; a row that found no place within ten seconds goes to the chat,
and so does every popup while the game's own popups setting is off. Chat itself stays in the chat. `[?]`

The Tools window is drawn with the game's widgets (`ui/host_tools`) and shows the tabs this player has by the rights as
they stand, following a change while it is open. It stands only while `net.cheats` is on (`coop/cheats/world_cheats`):
turning that off closes it, lets the spawn menu switch and the free camera go, hides the developer's readouts, and gives
the event keys back to the game. It opens only for a player who has something in it (the host or a solo player, the cheats
right, the free camera or a Developer tab), and closes when a change of right leaves him nothing. `[?]` The host, and a
solo player, have Items (every prop the game lists, from
its own prop renderer's name table, searchable, with a count, spawned in front of the host or at any player in the
session), Events (the game's events by kind, searchable; the picked one's pane runs it, completes it, and puts it on a
key; a Dangerous event, one that advances the story or moves players, asks in the pane first), Creatures (the game's
creatures), World (the balance, preset steps and a custom amount, added or removed; the clock and the snow) and Myself
(restore vitals and the free camera the host grants itself). While the developer switch is on, a Developer tab follows:
the position readout, and "Object labels", labels over nearby objects with their class, net identity, physics and health
(`coop/dev/object_overlay`, `ui/object_labels`), each when the host grants it. What acts on another player is on the pause
menu's Players page. `[?]`
A client sees Myself alone (the free camera when the host grants it or gives that player the cheats right), the
Developer tab with it while its own developer switch is on and the host grants one of its two tools, and, only while the
host gives that player the cheats right (the server setting "Let players use cheats", `net.allow_player_cheats`:
`by_mode`, `yes` or `no`, also in Settings > Multiplayer: Co-op rules, or the host's answer for that player), Teleport to
the host and the Items, Events and World tabs, World holding the points alone. `[?]` The tabs call `coop/cheats/cheat_request`: the host's call runs at once; a client's
is a `CheatRequest` the host checks and runs ([moderation.md](moderation.md)), so a client never writes the world.
The game's own Sandbox menu follows the same host's answer (`coop/cheats/sandbox_gate`): for a client without that
right its key (where the game itself would open the menu), its click and the toolgun's use are refused (the Remover
and Properties tools excepted, which the host judges by their own permissions), an open menu closes, and a hint says the
host turned it off, or for the toolgun that the host has not given it; the game's cheat menu (NumPad0) stays shut for
every client. These are refusals in the player's own game, so a changed client is not covered. `[?]`
The host answers for one player on the pause menu's Players page, in the block "What <name> may do in your game"
([moderation.md](moderation.md#the-rights-on-the-players-page)). Its row "Sandbox menu and cheats", which stands while
cheats are on and in a Sandbox game, cycles As in Settings, Allowed and Not allowed, written as that player's own
`multivoid.dev.local.cheats` entry, and adds "(now: allowed)" or "(now: not allowed)" when what the player holds
differs from what that entry gives. `[?]`

### In the game

The HUD is passive and always on: nameplates projected over remote players in the viewer's own style (name, and by preset the
ping, health as a number, sticks or a bar, hunger and sleep, the voice icon and a dark box), greyed and half-transparent
behind geometry (widgets of the game's own UI, `ui/nameplate_compose` and `ui/nameplate_widget`). The away mark, the game's
computer picture, stands before the name of a player whose pause menu has been up, or whose game window has not been in
front, for 3 seconds without a break, and goes at once when they are back (`coop/player/away_state`); the viewer's
`ui.plate.away` shows or hides it under Custom `[?]`. Then the chat's lines with a
fading tail (`ui/chat/chat_lines`); and the voice lines (`ui/voice_lines`). T opens the chat bar, Enter sends (after the host changed the chat under a typed line, the first one only says so), and one Escape
closes it without sending; the next Escape opens the game's pause menu (`ui/chat/chat_bar`). When the host's chat has
tabs, a strip of them stands over the lines while the bar is open, and Tab on an empty line opens the next one
(`ui/chat/chat_tab_strip`) `[?]`. The tilde
key is the game's, always. The players in a session are listed on the pause menu's Players page (`ui/pause_players/`): a card per player, and for the viewer's own grants a row of actions on the picked one. The mod's native buttons carry the game's own menu
sounds in their style, so they honour its volume settings (`ue_wrap/engine/slate_brush`) `[?]`.

The chat is two surfaces of the game's own widgets. The lines take no input and stand under everything; the bar is modal
while it is open, and a dialog that comes up replaces it. A line is built once, when it arrives, by the builder the
nameplate bubble uses (`ui/chat_line`), and the history is filled two rows a tick, so opening the bar builds nothing.
While the bar is open the history scrolls by the wheel, the scrollbar and Page Up and Page Down; scrolled up, it stays
where it is and says when new messages are below. The text size is the player's own row `ui.chat.size`.

The voice lines stand in the lower left corner, above the vitals: each other player heard over the radio (`Vesna (radio)`,
in slot order), then the player's own, only while it is true: `You`, `You (whisper)`, `You (radio)`, `Your microphone is
muted`, `No microphone` while a talk key is held and no microphone opened, or `You are muted: nobody hears you` while a
player the host has muted talks. One of the game's icons stands before each line. Nothing shows with nobody connected,
under the pause menu or while nothing is said.

With Show network stats on (Settings > Multiplayer: Interface, off by default), three lines stand in the lower right corner
while another player is connected and the pause menu is closed: the ping and the share of packets lost (on the host, the
worst of its links), then the rate and the session total down and up. They are widgets of the game's own UI in the HUD's stat
font and take no input (`ui/net_stats_panel`); the numbers are the session's once-a-second sample (`coop/net/net_stats`),
and the loss counts a packet that arrived out of order too.

While pictures of the host's are coming down, a fourth line stands above those three, whatever the switch says: how many of
the asked-for pictures have arrived, how many failed if any did, and the bytes (`coop/content_policy/transfer_hud`,
`ui/net_stats_panel`) `[V]` with the switch off, `[?]` with it on. A rig drill (`picture_drill_line`, `rig: VERDICT picture-line`; its red
`picture_drill_line_off` leaves the download out and must FAIL) reads it on the client of a picture drill `[V]`.

The Players page is where the roster is read and acted on: the pause menu's own **Players** button opens it (`ui/pause_players/`).
A card per player (nickname in its colour, skin picture, link and ping) lists the rows, host first; a row is picked by player
number, so a slot that changes hands drops the pick. For the picked player the viewer gets only the buttons their grants allow
(teleport to, bring here, kick, ban, cremate, strike with lightning while cheats are on, and for the host restore vitals); none of those acts on the viewer's own
row, which has one button instead, **I am stuck**, for every player of a co-op game, with cheats on or off: it puts the player's own body
on the nearest safe floor, and the line under the buttons says whether it did `[?]`. Ban opens a window that asks before it acts: a reason, and whether the player's address is refused too
(`ui/moderation_window`) `[?]`; the crematorium takes a second press. Each acts through the same command line a typed command would
(`tp #<n>`, `tphere #<n>`, `kick #<n>`, `ban` or `banid`, `cremate #<n>`, `lightning #<n>`), and the host's reply shows under the buttons. `[?]`
Another player's volume and a mute for you alone are on the details. The host also sees the join code, masked, with
Show, Copy and New code, and a switch for whether the game is listed `[?]`. Under the code the host reads the password the
running game asks for, `none` or a mask, with Show and Copy while there is one, and **Change**: its window holds the
password in a masked box, and Save takes effect for the next player who joins and is kept for the next hosting; an empty
box asks nobody, and players already in the game stay (`ui/host_access_window`, `coop/session/host_access`) `[?]`. While the game listens on a port (port forwarding,
or a NAT traversal game fallen back to hosting by address) the host also reads the port to forward, with a Copy that puts the number
alone on the clipboard and, unlike the code's, leaves it there `[?]`.

Under **Mute for me**, a viewer who holds `multivoid.mute` has **Mute for everyone** for another player who is not the
host. Ticking it opens the same window with a reason and "For how long" (10 minutes, the default, then 1 hour, 1 day or
until someone lifts it) and sends `mute` with that length; unticking it sends `unmute`. The check follows the roster's
flag alone, never the press, and the card of a muted player reads `muted on this server` for everyone `[?]`.

Under the picked player's buttons the host also has **Bring everyone here** and **Restore everyone's vitals**, disabled while
nobody else plays `[?]`. While cheats are off the page shows nothing of them: **Teleport to them**, **Restore vitals**, those
two and the line over them are gone, not greyed, and they come back on the standing page when the host turns cheats on `[?]`.

The host's page is taller and has tabs over its list: **Playing** (the page a guest has), **Seen before** and **Banned**, and it
opens on Playing. Seen before lists everyone who has joined this server and is not playing now, with when they were last seen
and "Banned" on a banned one; Banned lists each ban with its date and reason. Picking a row tells about it on the right: the
player id, and for a ban the reason and whether their address is refused too. Seen before has **Ban...** (the same window),
Banned has **Unban**, and the line under the list says what became of it. The lists follow the stores as they change, with no
timer (`ui/pause_players/pause_players_records`, `coop/moderation/seen_players`, `ban_list`) `[?]`.

Its **World rules** button, beside Back, opens "Rules of this world" for every player (`ui/world_rules_window`). On the left
are the co-op rules: the host's replicated server settings, in the Settings section's order and words, following the host's
changes while the window is open; a guest reads that the window waits until every one of them has arrived. On the right are
the game's own world rules in the game's own list (`ue_wrap/world/game_rules_list`) with its controls disabled, the mode, and
which rules differ from the game's defaults. Hovering a line of either side says what it does. The window changes nothing;
Back and Escape close it `[?]`.

After World rules, a guest of a host that offers pictures, models or its skin file also has a **Custom content** button while Custom
content from servers is "Ask me"; it opens the choice window again (`coop/content_policy/offer`) and its label counts
the host's files this PC does not have for want of a yes, those of a kind answered No included `[?]`. A yes without Remember
covers the files the window listed; files the host adds later open no window: one line of the kind "new custom content" names
that way back, one for those added close together, pictures, printer models and the host's skin alike `[?]`. While the number is not 0 a
line under the player count says it too: without those files, models are plain boxes, pictures are not shown and the
host is seen in its backup skin `[?]`.

The video camera's hint: a dropped camera keeps recording, and a recording counts as a running event, so the pause
menu's Save stays off until it stops. A player stops it with the record button of the camera's own screen (right click
with the camera in hand), or on a camera that is put down by looking at it: hold Alt, hold use until the action menu
opens, let use go (a click or a held use without Alt only pauses it). Its 720 s limit and a flat battery stop it too.
The first recording of a run of the game says the first way as one row of the game's hint feed, with the key the player
has on the `rotate` action, as the game displays it `[V]`. The overlay's state is read from the game's one camera manager
when the manager rewrites it: a watch on its `updUI`, the one function that sets the overlay's visibility
(`ue_wrap/devices/video_camera`, `coop/player/vidcam_hint`) `[V]`. A rig drill (`vidcam_hint_drill`,
`rig: VERDICT vidcam-hint`; its red `vidcam_hint_red` leaves the watch out and must FAIL) starts a recording with a
click, counts the row, opens the camera's screen, stops the take and starts a second one with its record button, and
closes the screen `[V]`.

### The mod's settings, in the game's Settings screen

The mod's own settings are rows of the game's own Settings screen (`ui/mod_settings`), on a page of their own: a Multiplayer
button beside Hide all, Language and Binds swaps the game's list for ours in the same window, and reads "Game settings" there
to swap back; every opening of Settings starts at the game's list, while staged values, folded sections and scroll places
survive a swap `[?]`. Hide all on our page folds our sections while any stands open, else opens them `[?]`. They
stand in ten sections, by
subject `[?]`: Profile (name, skin with its picture and a list of pictures, name colour as a preset and as HEX,
whether your own name shows above your head, whether server lists show your name; while the server denies this player hiding their nameplate, it opens with a line saying so), Connection (master server and relay, Route (ICE), custom master server),
Hosting and Co-op rules (the host's rows, each opened by a line on what they are for; a joined player sees neither),
Custom content (with a button that forgets the remembered servers, after a dialog asks), Voice chat (with the host's voice range), Interface (the chat's
text size, network stats, language, the two Hide rows), Messages (where each kind of system line shows, and the host's five switches),
Nameplates (a style: Off, Minimal, HUD stats (the default),
Terminal, Classic bar or Custom `[?]`; the twelve Custom rows (name font, name colour, ping, health, health position, health
colours, hunger, sleep, voice icon, away mark, chat bubble, backdrop) open only while the style is Custom and show the shown style's
values while closed; a Size row for the plates in every style `[?]`; a Customize row starts Custom from the style shown;
an enlarged preview plate under the rows follows every change before Apply), and Help (the other
mods of the game with their versions, a row hidden with none, a button that opens the report window, and a button that
shows `multivoid.ini` in its folder) `[?]`.
A row that does nothing under another choice is greyed, keeps the player's own choice, and says above its help line why and
what opens it: Output device while voices play through the game's audio, a Messages row while the host's switch for that kind is
off, Size under the style Off, the Custom rows and Customize; the voice activation threshold is shown only while the
player talks by voice activation (`mod_settings_row_rules`) `[?]`.
A setting says where a player changes it at
its definition (`coop/config/config_registry_rows.inc`), and `.github/ci/settings_rows_gate.py` holds that every product row
says so and that the rows placed in Settings are the rows of this screen `[?]`. A header is the section's name alone, which
`.github/ci/connection_words.py` keeps; a text that says "Settings > Multiplayer: Connection" means the button, then the
section. Each row is one of the game's own settings slots, so it
looks and hovers like the game's, and its description is the help line the screen shows at the bottom. One thing differs on
these rows: a drop-down is as wide as its widest choice, at least the game's own width and at most half the row
(`mod_settings_combo_width`), so only a choice longer than that is cut `[?]`. The table of the rows is
`mod_settings_rows.inc`. The sections are added when the player presses Settings in the main menu or in the pause menu (each a
`ui_menu_C` with a screen of its own), and filled from the config at every press; the presses of the rows and of Apply, Back and
Reset are followed by process-event observers on their widget-delegate handlers, with no script-gate hold `[?]` (the Binds screen
below is the one exception). The game's model
is kept: a change is staged, Apply writes every staged value through the row's own config writer, Back and a new press drop it,
and Reset sends every row to its default except the text rows (name, master address, HEX colour), the skin, the colour preset, the nameplate Custom rows (Reset sets the style back to HUD stats) and Show my name above my head, Show my name in server lists, Master server and relay, Route (ICE) and Voice chat, which keep what the player chose. The skin row is the
game slot's button page: a picture of the skin (drawn from the skin on the preview mannequin and kept in the mod's data folder) beside its name, and
a click opens the kit's picture list; the pictures bake one a tick only while the Profile section is on screen `[?]`. A
row's description says when it applies at the next launch. The game's own settings are never written by these rows `[?]`. The rig
drill is `mod_settings_drill` (`menu`, `pause`, `binds`, `binds_pause`, `profile`, `page` for the button and the two lists, and
`headers`, which judges that no header begins with the button's word and none is cut).

The mod's keys (push to talk, radio push to talk, whisper, mute microphone, the ping, chat, the server list, the cheat
menu, the free camera, and the screenshot) are rows of the game's Binds
screen, under a header "Multiplayer: Keys" cloned from the game's own categories, each a `uicomp_keybindSlot_C` of ours that never enters the
game's key arrays. The game's `setBind` and `gen` are called by name inside its graphs, so the script gate is held from the
Settings screen's Binds button until the Binds screen's Back, the game's Escape (the settings screen's `resume` and the menu's
own `resume`, each watched by name: the pause menu's closes it, the main menu's leaves the Binds page shown and the hold taken;
and a check that the screen is still the menu's shown page at each event the watches see), the settings screen's own Back
or Settings, or a world change; with any of the screen's watches not live no row is listed and no hold is taken
(`ui/mod_settings/mod_settings_binds_*`): a key given to one of our rows is refused to the game's `setBind`, converted through
one table of engine key names and key tokens, written through the row's config writer. Refused, with the reason beside the
row: Escape, a key another function of the mod holds or an event is bound to, with any modifiers, and a mouse button for
chat, either menu or the free camera `[?]`. The server list and the cheat menu never listen at the same time, so those
two may hold one key. Push to talk, chat, the server list and the cheat menu cannot be left without a key. The row's
reset sends it to its registry default, refused the same way when that key is held; the game's own Reset on that page
sends every row of ours to its default unasked. The ping's, the cheat menu's and the free camera's rows also say so
while another function of the mod or a bound event holds their key, since they give way to both `[?]`. The cheat menu's
and the free camera's rows stand, and hold their keys, only while cheats are on: in a world by the switch itself, in the
main menu by the switch's row on the Settings page `[?]`. An event bind saved on the ping's or the screenshot's key is
kept: neither takes its press, so both act `[?]`. One saved on the cheat menu's or the free camera's key is kept too,
and takes the press `[?]`.

### The game's notifications

The game's corner toasts, console lines and alarms are never networked: each machine's own game
evaluates its local state and paints its own widget from it. The mod does not touch the widget. Where a notice has to appear on every peer, the mod
drives the STATE that produces it and lets each game paint its own: a mail mirrored into a
client's inbox rings that client's own laptop, and the signal servers' broken set is
host-authored and driven into each client's server boxes, so a client never authors a false
"server down". The purely local notices (an item that cannot be used while held) are left
alone.

### The quick-slot bar's icons

The bar across the top of the screen draws one icon per carried item, and those icons could be
blank after a world load until the player touched something. One Blueprint verb
rebuilds the bar whole: it lists what the player carries, clears every slot image to the engine's
placeholder black, then writes each icon from a lookup into two tables that must agree -- a name
table on the prop renderer actor, and a texture array on the game instance.

Those tables are not ready when the world is. The renderer draws every prop in the game to a
texture and publishes the pair when it has finished, which takes seconds, and the game's own
post-load refresh of the bar runs before that. Measured on the test rig, that refresh ran about
eleven seconds after the world came up with the texture array still empty; every lookup came back
with nothing and the black stayed. Nothing rebuilt the bar afterwards either: at the moment it
publishes, the renderer refreshes the equipment panel and not the bar, nothing binds the delegate
it broadcasts, and the game mode's handler for the matching event is empty. So the bar stayed blank
until some ordinary action -- a pickup, a drop, opening the inventory -- rebuilt it, which is why
touching an item cured it.

That ordering goes wrong without the mod as well. Measured on a first load with the mod's own
library absent -- the loader, one read-only script and nothing else in the process -- the name table
and the texture array were published 269 ms apart and all ten slots were still on the placeholder
five seconds later, while the first slot held an item whose name and count were both drawn. The same
save, loaded the same way with the library present, published them 274 ms apart and ended
identically. So the window is the game's, and nothing the mod does per frame widens it.

The mod supplies the notification the renderer never sends. Once per world, when both tables are
ready and the bar is showing no icon for something the player is carrying, it calls the game's own
rebuild verb once and stops asking. It reimplements nothing and edits no asset. The trigger is the
bar disagreeing with what the player carries rather than the moment the tables fill, because a
world load runs as one long blocking call and a run was measured where the tables filled inside
that window, between the game's refresh and the mod's first look; asking whether the bar is wrong
still answers correctly afterwards. The texture array lives on the game instance rather than the
world, so a second world loaded in the same process finds the icons already built and the question
costs one comparison.

It reaches a world with no session as well as one with a session, and for a release it did not. The
rebuild rides the session's tick, and the branch that carries it in a world with no session was
chosen once at startup, from whether the process had booted straight into gameplay -- so a launch
that starts at the main menu, which is every launch a player makes, never reached it however long it
then spent in a world. Two things were wrong at once. The branch's guard named a state and held a
boot fact, and it is now two questions: whether this process auto-loaded a world of its own, which
only the test rigs do, and whether a gameplay world is up right now, which is asked of the module
that owns world identity every tick. Underneath it, the wrapper that reads the bar borrowed its
handle on the game mode from the sleep module, whose lookup is driven by a coop session, so off a
session it answered nothing and every read failed; it resolves its own now. Measured after both: a
menu launch, a load, no session, and the first slot went from the placeholder to its texture, with
the two tables published 233 ms apart in that run.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| the browser's list | the master chosen with the tabs | fetched on open, on refresh and on a tab switch |
| which master is chosen | the player, in the ini's `net.master` | written on a tab click |
| the hosting choices | the host, in the Host this game window | read when the world is up; the reachability and the listing are announced once |
| the loading state | the joining client | a snapshot the cover shows |
| the version line's verdict | the master's latest record | silent without one |
| the thanks list | `assets/thanks/thanks.txt`, published to the master | the higher revision of the build's copy and the master's last word |
| nameplates | a game-thread snapshot | the game's own UI widgets, placed on the game thread |
| the Players page | a game-thread snapshot | the game's own UI widgets, placed on the game thread |
| the notifications | each machine's game | the state behind them is synced, not the toast |

## Wire messages

None of its own: every surface renders a snapshot owned by a lane on another page. The preferences
it edits (skin, nameplate, colour) travel on the players page's kinds; the lobby list, the
update check and the thanks list are the master server's HTTP.

## Late join

The join's cover is the joiner's own view of the join; the
Players page fills as roster rows arrive; nameplates appear with each puppet's first pose.

## Known limits

| Limit | Evidence |
|---|---|
| The native screens' frames do not yet reproduce the game's bevelled, nested border material; the flat border was measured wrong | `[V]` [votv-ui-style.md](votv-ui-style.md), the frame section |
| The game's own toasts a client self-generates from diverged world state are not suppressed or mirrored; only the server state behind one family is driven | `[V]` `coop/interactables/serverbox_sync` is the one family |
| The quick-slot bar's rebuild has been confirmed on a load issued through the game's own load call, not on a click of the menu's Load button; a second load in one process cannot close that, since the texture array survives the world | `[V]` `harness/world_boot`, the same call the button ends at |

## Code map

| Concept | Files |
|---|---|
| the thanks roll | `ui/thanks_roll`, `coop/thanks/thanks_list`, `assets/thanks/thanks.txt`, `resources/thanks.rc` |
| the main menu and the native screens | `ui/multiplayer_menu`, `ui/server_browser_native` with `ui/server_browser_rows`, `ui/server_browser_tabs`, `ui/server_browser_actions`, `ui/server_browser_panels`, `ui/server_browser_surface`, `ui/server_browser_page`, `ui/host_session_settings`, `ui/host_bar`, `ui/native_screen_rows`, `ui/browser_input_screens`, `ui/native_screen`, `ui/native_text_field`, `ui/native_row_list`, `ui/native_tabs`, `ue_wrap/engine/umg_build` |
| joining and failing | `ui/join_cover`, `ui/end_reason_dialog`, `ui/boot_warning_dialog` |
| the settings check | `ui/settings_check_dialog` |
| the window's keys | `ui/window_filter`, `ui/mod_keys`, `coop/input/input_owner` |
| the two menu keys (F1) and the Tools window | `ui/menu_key`, the `ui/host_tools/` folder |
| the free camera's key (Home) | `ui/camera_key`, `coop/dev/freecam` |
| the screenshot key (F12) | `ui/screenshot_key`, `harness/screenshot` |
| the object labels | `ui/object_labels`, `coop/dev/object_overlay` |
| the report window | `ui/bug_report_window`, `coop/bug_report` |
| the HUD | `ui/voice_lines`, `ui/game_icons`, `ui/net_stats_panel`, `ui/chat/chat_lines`, `ui/chat/chat_bar`, `ui/chat/chat_suggest`, `ui/chat/chat_emoji_grid`, `ui/chat_line`, `ui/link_format` |
| the video camera's hint row | `coop/player/vidcam_hint`, `ue_wrap/devices/video_camera` |
| the Players page | the `ui/pause_players/` folder (the page, its model, the cards of its windowed list, action band, details, status lines and the host's record tabs), `ui/host_access_window`, `coop/session/host_access`, `coop/input/clipboard` |
| the rules window | `ui/world_rules_window` (opened by the Players page's World rules button), `ue_wrap/world/game_rules_list`; its drill is `coop/dev/world_rules_drill` |
| tests | the browser screenshot run, scripted on the rig, the Players page drill (`pause_players_drill`), the network stats drill (`netstats_drill`, two players) and the voice lines drill (`voice_lines_drill`, two players) |
