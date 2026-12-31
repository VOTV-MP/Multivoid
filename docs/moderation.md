# Moderation and rights

## Purpose

Who is in a session and what may be done to them: the roster, kick and ban, the commands, the
rights a host gives a friend by name, and the cheats. The words for who decides what are on
[rules.md](rules.md); the remote player itself is on [players.md](players.md).

## How it works

### Roster and moderation

The roster is read and acted on from the pause menu's Players page (`ui/pause_players/`, described in ui.md). The same page's World rules button shows every player the rules the world is played under `[V]`. The host's page also has the tabs Seen before and Banned `[?]`.
Slots are recycled, so who is in a slot is a token, never a boolean (`coop/player/roster_ledger`).
A row carries a session-unique player number, zero when the slot is empty, the host's number for
the occupancy that its relay stamps, and everything true of the person while they are there:
nickname, skin, colour, and how they are connected, which the
host measures from the connection and publishes so every board shows the same value. A departure
is a row transition, which is how a lost disconnect and a fast replacement heal the same way.

Kick and ban act only inside a running hosted session (`coop/moderation/`). A ban records the
player's id, and their address when the host saw their own (not a relay's), with the nickname
and the reason, in the hosted server's folder. Both are checked right after the identity proof,
before a seat is spent, on every transport, and the ban survives host restarts; the host also
keeps a seen-players file, which the Players page's Seen before tab lists. A nickname is never a ban
key: anyone can type any name.
The kicked or banned player lands at the menu with a modal saying which, under a stable code
([join.md](join.md) lists them). It names nobody by itself; under a friend's kick, ban or crematorium stand
By "<name>" and, when one was typed, Reason: <reason> on a line of its own, written in the reader's language from the
name and reason the close carries apart. `[?]` Beside the ban check, the accept edge caps how many
connections one address may open in a window (sixteen per thirty seconds by default, a host
setting), the shape of MTA's join-flood protection (`coop/net/connect_history`).

The host's moderation is a set of commands -- `/kick`, `/ban`, `/banid`, `/unban`, `/tp`, `/tphere`, `/cremate` -- which the Players page runs for the host, as it does `/mute` and `/unmute`
([voice-and-chat.md](voice-and-chat.md#the-mute)). A friend can be given `/kick`, `/ban`, `/banid`, `/unban`, `/tp`, `/tphere` or the two mute commands by a line in the server's permission files
(`multivoid_servers\<server>\permissions\users\<their player id>.json` in the [mod's folder](install.md#your-files), LuckPerms' format, e.g. `{"permissions": ["multivoid.kick"]}`; a player's id shows when you pick them on the
Players page's Seen before or Banned tab `[?]`). `/tp <who>` (also `/goto`) takes you to a player, `/tphere <who>` brings one to you; neither works on a player still joining or sitting in a seat, and
each trusts the position the other game reports, with one test `[?]`: when a friend (not the host) brings somebody, the host looks in its own world at the place the friend's game names. It refuses a
friend who sits in a vehicle, is more than 3 m over any floor, is where nobody can stand (inside something solid, or crouched in a vent), or is on one of the separate maps below the world, and otherwise
puts the player on the floor it found; a hollow inside a thin shell passes, for the test meets surfaces `[?]`. `/tp` needs the setting "Cheats"; `/tphere` does not, and tells everyone `[?]`. Friends can bring one player once in 30 seconds between
them ("<name> was brought to somebody 12 s ago. Wait 18 s."); a refused bring does not count, and the host has no limit. A command's reason keeps the characters a nickname may hold: invisible and direction-changing ones are dropped, letters written
right to left stay. A player who has the cheats right (below) has `/tp` and the free camera with it. The host can allow everyone `/tp` with `/mv group default permission set multivoid.tp true`, keep
it from one player who has the cheats with the same line set `false` on that player, or deny itself a command in a file named by its own id. A player whose file sets `multivoid.kick.exempt`
(`.ban.exempt`, `.tphere.exempt`, `.mute.exempt`) is safe from a friend. Nobody but the host acts on a moderator: a player whose own file gives kick, ban, mute or the crematorium,
whatever `default` gives, or to whom another group gives one of these that a player the host said nothing about lacks. A friend's kick, ban, mute, bring or crematorium against such a player, here or
not, is refused: "<name> helps the host run this game: only the host can do that." A right that comes from the `default` group alone protects nobody.

Every mute and ban keeps who made it, and one the host made stays the host's. A friend can neither lift, replace nor shorten it ("The host did this: only the host can change it."); a friend can do all
of that to what a friend made, and the host to everything. A mute that has ended stands in nobody's way. A friend's ban holds the player's id only, never an address, so it cannot lock out somebody
else who plays behind the same one.

`/cremate <who>` sends a player to the crematorium; the Players page has it as **Send to the crematorium...** (it asks again before it acts). The host opens the nearest cremator's door and orders the
player to its firebox, the way `/tphere` moves a player. The cremator's burn volume taking the player in is the landing: the host then shuts the door and pulls the lever, unless the machine is already
running. From there the game's own cremator does the rest, on the player's own screen, and the host reads the death from the player's health in the pose stream. A death counts as a cremation only when
the player's pose showed it burning first; it tells whoever ran the command "<name> was cremated.", then ends the player's session with the code MV-H35, "You were sent to the crematorium." and the
name of whoever sent them, and writes that kick to the moderation action log. The right is asked again as the player lands and before the kick: when the one who sent them has left, was kicked or
banned, or lost `multivoid.cremate`, the player is let go with the door left open, or, after a burn that already ran, is not kicked. A friend's trip also ends this way when the player has become a
moderator meanwhile ("<name> now helps the host run this game, and stays."); the host's own trip does not ask. **`/cremate` ends in a kick, and `multivoid.kick.exempt` is not consulted**: the
command's own node protects, a player holding `multivoid.cremate.exempt` cannot be sent by a friend. Nothing is locked: no movement lock and no position lock, since the closed door and the game's burn
replace them; the waits are bounded by counts of the player's own poses, not by a clock. The other outcomes are one line each and no kick: the player survived (the run ended while the player lived and
had stopped burning, or kept burning past the bound), left, died before landing, died in the cremator but not by its fire, did not land (the order did not apply, or the burn volume never took them in;
the door is left open and the order is never repeated), the cremator would not start, the cremator is gone, or the sender's right was lost. The command needs the node `multivoid.cremate` for anyone
but the host. It refuses the host, the caller itself, a player who is still joining or not alive, one already on the way, a cremator another trip holds (the refusal names whom it waits for or is busy
with), and a cremator whose burn volume cannot be watched yet. Other admins holding `multivoid.cremate.notify` are told what was done and how it ended.

The host's Players page also has **Strike with lightning** and **Lightning x10 when outside** for another player (`coop/moderation/lightning_verdict`), no command and
no right of a friend's. Each strike is the game's own, borne at the player's feet in the host's world, so everyone sees and hears it and its blast hurts whoever is near. The first
strikes at once, under a roof too. The second owes the player ten strikes: they first spend a whole minute under the open sky, counted anew when they go in before it is over, then are struck
every second and a half, two owed players in turn. Dead, under a roof or gone, what is left waits and goes on outside; the button then reads **Call off the lightning (n)**. What is owed
lies in `multivoid-lightning.txt` in the [mod's folder](install.md#your-files), a line per player, `<nick> <strikes>`, the nick in any case and no number meaning ten; the host may write
it by hand while the game is closed (`coop/moderation/lightning_list`). A nick is no proof of who somebody is: whoever joins under it is struck. `[V]` (`lightning_verdict_drill`)

With the rule `world.feather_lightning` on (the default) the host also notices the feather dupe, one player pocketing a bird's nest and laying it out again and again, each time for a new roll of
feathers (`coop/moderation/feather_watch`). It counts the nests a player lays out as the drops pass, a guest's where the host accepts it and its own at the game's drop, and polls nothing. A sixth
within ten minutes owes that player, the host too, ten strikes as above, never more than ten at once, and tells them "Duping is forbidden!" `[V]` (`lightning_verdict_drill`) A nest a
guest spawns by a menu counts as laid out: the drop does not say where it came from.

The same files can be edited in game with `/mv`, in LuckPerms' `/lp` shape: `/mv user <who> permission set <node> [true|false]`, `/mv user <who> parent add <group>`,
`/mv group <name> permission set ...`, `/mv creategroup <name>`, `/mv user <who> info`, `/mv listgroups`, and `/mv reload` after editing a file by hand; `/help` lists them all. The host can run every
one; a friend runs the ones the host granted (`multivoid.mv.user.permission.set` and its siblings; editing a player who is not online also needs that node's `.offline`), and no friend can take one of
the mod's permissions away from the host. **Any** `/mv` node that changes a player or a group makes its holder a full admin, moderators included: with it they can give themselves every right. One entry only the host writes: a new yes on `multivoid.set.cheats`; a
group the host gave it to still passes it to whoever joins the group. `[?]` Each
change is written to the files at once. Every admin action that changes something -- a kick, a ban or unban, a teleport, a server setting changed, a permission edited -- is recorded in
`permissions\actions.jsonl` in the server's folder (at 4 MB it becomes `actions.old.jsonl` and a new one starts); a player holding `multivoid.admin.log` is told of every permission change. A command rewrites the one file it changes in its own layout, so keep
notes elsewhere, not as extra keys in a permission file.

For the rights a host usually hands a friend there is one shorter command: `/mv user <who> rights <line> yes|no|default`, with the lines `kick`, `ban`, `mute`, `cremate`, `bring`, `print`,
`tool-remove`, `tool-change`, `rules` (change the co-op rules), `cheats-switch` (turn cheats on and off for everyone) and `cheats`; `rights run` gives `rules` and the first five, which help run the
game, and `rights clear` removes the permanent yes entries of all of them. Only the host can use it,
whatever nodes anyone holds. `<who>` is a number (`#2`) or a full id, never a name: a stranger can take a friend's name. The reply says when a timed,
group, context or wildcard entry still decides otherwise.

The host's server settings -- today the voice range, `voice.distance_cm`, in centimetres, and
"Allow other mod builds", `net.allow_other_builds`, which admits players on another Multivoid build
([join.md](join.md)), and "Allow the backrooms", `world.backrooms` (see [Another map: the
backrooms](players.md#another-map-the-backrooms)) -- change with
`/set <setting> <value>` and go back to their default with `/reset <setting>`; every peer follows
at once. When a server setting such as the voice range changes, every player's chat says so. The game's Settings
show each of them, in "Multiplayer: Voice chat", "Multiplayer: Hosting" and "Multiplayer: Co-op rules", and write them the same way. A
friend given `multivoid.set` changes the co-op rules only, for this game, never the host's file, cheat switches or
host settings. A setting that holds a password is never set or shown by command.

### Cheats

With "Cheats" on ([rules.md](rules.md)), the host's Tools window (F1 unless rebound; Items, Events, Creatures, World, Myself, Developer; [ui.md](ui.md)) is the host's in full. `[?]` The server setting
"Let players use cheats", `net.allow_player_cheats`, rules players the host has said nothing about: `by_mode` (default) gives the Sandbox menu in a Sandbox game, `yes` the menu and the cheat tools in
every mode, `no` neither; other values read as `no`, and the old on or off words are rewritten at the next start. `/set` or Settings > Multiplayer: Co-op rules changes it; every player is told. What
the host set for one player on the node `multivoid.dev.local.cheats` wins over it either way. The cheats right also gives the teleport (`multivoid.tp`) and the free camera
(`multivoid.dev.local.freecam`), unless an entry on that node says otherwise. Each client is sent its own two answers as grant bits (Source's `sv_cheats` is a switch alone, MTA's per-right check
answers one player). With the cheats right, a client's Tools window gains the Items, Events and World tabs (and Teleport to the host, a client-local move), and each use is a `CheatRequest`: a prop
name, a count and where (in front of the sender, at a player, or at a point), a signed amount of points, or an event name. A player's creature from either spawn menu or the spawn tool is asked at the point his game chose. The host judges everything and runs the cheat itself; the client writes nothing. It
refuses a sender without the cheats right (an unproved id has none), a name that is not text, a count over 10 or an amount over 100000, an item the game's own list lacks or whose class does not load,
an unknown event, an event that is not Safe or is a story event, a prop that explodes, a row that ends the game of whom it touches, a character the other players are not shown, a point over 1020 m from the sender, a spawn from or during a visit to another map, a seventeenth creature alive of those players asked for, and a sender past its budget `[?]` (ten tokens refilled three a second, a request costing one and a spawn one per
prop; a client keeps the same bucket and offers nothing past it, and a request from a world not yet announced is dropped unanswered). A removal of points stops at zero, and one that would change
nothing fails. Each request is logged on the host with the player's name and what came of it, and the host's chat says what each player did; the player is told the result (`CheatResult`). A spawned
prop is an ordinary host spawn, expressed to every client by the prop lane; a credit is mirrored by the balance lane; an event is broadcast by the event watch.


### The rights on the Players page

For a guest the host has picked, under the voice part, and under "Player id" on Seen before, the host's page shows
"What <name> may do in your game" (`ui/pause_players/pause_players_rights`): a check per line of the rights table
(`coop/permissions/rights_lines`) in two columns, Running the game (kick, ban, mute, the crematorium, bring) beside In the
world (the 3D printer, removing and changing with the tool gun) and Co-op rules (change them, the cheats switch), the cheats row, and two buttons. A check shows what is
in force for that player, read by their id; a press asks for the other answer through `mv user <who> rights`, writing
`default` when the answer without the player's own entry is already the wanted one (`coop/permissions/rights_view`).
"Let them run the game" is pressed twice and gives the first column and the right to change the co-op rules; "Take back what I gave" removes what the host gave
that player for good, the permanent yes entries, cheats included, and leaves a no and the timed, context and wildcard
entries. The reply line under the page says the outcome, or the command's own lines where a group, a context, a
wildcard or a timed entry still decides; after a take-back those lines stand in place of "Taken back" and name the
rights that help run the game. The block follows the permission model's count and the end of a timed entry, so it
repaints at a change made by command or at a lapse, and with a rights file that cannot be read it says so and gives
nothing. On the host's list a moderator's card reads "Moderator". `[?]`

A guest is told in their chat what they hold, at the join and at each change, in words of the same table
(`coop/permissions/rights_told`); a command they are refused names the right the host has not given. `[?]`

A guest's Players page follows their grant bits. Their own row says "The host lets you: ..." for what they were given
beyond the usual and "The host does not let you: ..." for what was taken, and neither with nothing changed. A guest with
a right has its button on another guest's row, the crematorium's with the same second press as the host's; the host's
row offers a guest Teleport to them alone. The line under the details names the acts the guest has, and says that a ban
and the crematorium ask to confirm; the host reads that last sentence alone. `[?]`

## Who owns what

| State | Owner | Shape |
|---|---|---|
| roster, kick, ban | the host | rows asserted as state; a ban by id and address at the identity proof |
| rights and permission files | the host | entries in the server's permission files, changed by command or by the Players page |
| what a guest holds | the host | the host's answers, sent to that guest as grant bits |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `RosterRow` | the host to all | who occupies each slot ([players.md](players.md)) |
| `PermissionGrants` | the host to each client | that client's grant bits |
| `TeleportClient` | host to one peer | a placement; the administration action, not the join |
| `CheatRequest`, `CheatResult` | a client to the host; the host to that client | one cheat a player asks for (spawn props, change the points, fire an event) and what the host did with it |

## Late join

A joiner is checked against the ban list right after the identity proof, before a seat is spent, and is sent their
grant bits, so the rights they were given while away are in force from the join. `[?]`

## Known limits

| Limit | Evidence |
|---|---|
| A ban is by player id and, on a direct link, by address: a banned player with a new identity key who comes from a new address or through a relay is a new player, and an address ban refuses whoever shares that address | `[V]` `coop/moderation/ban_list` |
| The connection cap is by address too, so players behind one router share it; over a relayed internet route it counts by the identity a peer proves, so a peer that rotates its identity there gets a fresh count each time | `[V]` `coop/net/connect_history` on the direct lane; `[RD]` on the internet lane, from the transport's source |

## Code map

| Concept | Files |
|---|---|
| the roster | `coop/player/roster_ledger`, `coop/player/roster` |
| moderation | `coop/moderation/moderation`, `coop/moderation/ban_list`, `coop/moderation/seen_players`, `coop/moderation/lightning_verdict`, `coop/moderation/feather_watch`, `coop/moderation/lightning_list`, `coop/moderation/mute`, `coop/moderation/mute_list`, `coop/commands/moderation_commands`, `coop/commands/mute_commands` |
| rights | `coop/permissions/permission_host`, `coop/permissions/rights_lines`, `coop/permissions/rights_view`, `coop/permissions/rights_told`, `coop/commands/mv_rights`, `ui/pause_players/pause_players_rights` |
| cheats | `coop/cheats/cheat_rights`, `coop/cheats/cheat_request`, `coop/cheats/sandbox_gate` |
