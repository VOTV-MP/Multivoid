# A player's name and nameplate

## Purpose

What the others read as a player's name, who decides it, and the plate over the head. The rest of what a peer sees of a
player is on [players.md](players.md).

## How it works

### The name

The host is the canonical namer. Two clients typing the same name each believe they are unique,
so the one peer that sees every name assigns the display name (a duplicate becomes the name with
a number) and every peer, the named one included, adopts what it is handed
(`coop/player/nickname_arbiter`). Arbitration keys on the roster's occupied rows, so a
reconnecting peer is never renamed for colliding with its own not-yet-reaped ghost.

A name changed in Settings during a session is changed for everyone at once. A client asks the host
(`NickChange`); the host checks the ask, gives the name out as it does at a join, no more often than a
skin change, and sends the player's roster row to every client, the asker among them. The asker shows
its new name when that row arrives, so an older row still on the way cannot put the old name back. A
refused ask is answered with the asker's own row `[?]`. The host changes its own name the same way, and a number it takes
because a guest holds the name is not kept in its ini `[?]`. A muted player's new name waits for the mute's end
([voice-and-chat.md](voice-and-chat.md#the-mute)). `[V]` `rename_drill`: three peers read three changes alike.

A name may be written in any script. One place owns the encoding (`coop/text/utf8_codec`), and
two different caps are stated separately: the display policy counts codepoints, the wire and the
buffers count bytes at four times that, so a name that satisfies the policy fits whatever script
it is written in. A single byte cap would give ASCII twenty characters, Cyrillic ten and CJK six.
Bytes arriving from another peer are decoded strictly and a malformed field is refused whole
rather than repaired, because a repair invents a name nobody chose.

Uniqueness is decided on what the name LOOKS like, not on its bytes. Names are drawn by the
game's fonts, and a letter no face has comes out as one box, so two names sharing no character at
all can appear identical; the arbiter folds every character the game's fonts do not draw to a
single sentinel before comparing, so those names collide and one of them takes the number. The set
of drawn characters is baked at build time (`coop/text/drawn_set`), never read from the local
machine, so every host answers the same whichever Windows fonts it has. A name is stored composed
(NFC), so a letter typed with a loose accent is the same name as the letter typed whole. `[?]`

### The nameplate and the colour

The nameplate is a widget of the game's own UI at the projected head, faded with distance (`coop/player/nameplate`,
`ui/nameplate_widget`), drawn in the viewer's own style: four presets, Custom rows, or Off for no plate at all
(`coop/player/plate_style`, `ui/nameplate_compose`), a machine setting that changes only what this viewer draws, with
nothing sent `[?]`. A per-player preference hides your own plate from others; the host can deny one player that
(`multivoid.plate.hide`, granted by default), and that plate then shows `[?]`. A nickname colour is a per-player preference every
surface (plate, chat, the Players page) reads from one store (`coop/player/nick_color`). The Players page renders a game-thread snapshot of the roster (`coop/player/roster`, `ui/pause_players/pause_players_model`).

## Who owns what

| State | Owner | Shape |
|---|---|---|
| the display name | the host | assigned for uniqueness; every peer adopts it |
| the plate's visibility and the name's colour | that peer | a preference, relayed to all |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `NickChange` | a client to the host | a new name asked for during the session; the answer is the `RosterRow` |
| `NameplateChange`, `NickColorChange` | each peer, relayed | the two preferences |

## Late join

The roster rows, the plate and the colour preferences are in the set of messages a host may send before the joiner's
world exists, so a choice made during the load is not lost.

## How to check it

The drill is `rename_drill` (`trio`, `late`, three players); the host says `rig: VERDICT rename`.

## Code map

| Concept | Files |
|---|---|
| name, colour, nameplate | `coop/player/nameplate`, `coop/player/nick_color`, `ui/nameplate_widget` |
| one name a player | `coop/player/nickname_arbiter`, `coop/text/utf8_codec` |
