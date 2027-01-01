# Sounds of the world

## Purpose

A sound one machine's game plays is heard there alone. This page is about the one-shot sounds the mod carries to the
other players, a player's own and the host world's. The rule under it: a client's sound is an ask the host judges, never
a state.

## How it works

`PlaySoundAtLocation` is a local one-shot, so a sound a Blueprint plays at a place on one machine is heard there alone:
a player's melee hit (`mainPlayer_C::attack`, the struck material's impact sound) and the vent knocker's knocks
(`kocker_C::knock`, an event actor on the host alone) reached no other player (Ghezra/Multivoid#41, #39). A pre hook on
that call sends the sound when the calling function is on the lane's list: a player's own, from the machine whose
player ran it, or the host's world, from the host (`SoundAt`). A sound crosses as an index into a table every peer
builds the same way, never as a path: the distinct impact sounds of the game's `list_physSound` table (34 on this build,
read through a verified walk of it, `ue_wrap/world/physsound_table`), the knocker's knock, the church's bell, the
analyzer's spark and the players' own sounds (`coop/world/sound_catalog`). A sound's name is compared without case, since
each machine's game keeps the spelling it met first, and the entries are sorted by that name `[V]` (`sound_drill` with the
clients' names in capitals: the same index on three machines). Each entry carries the
callers that may play it, its falloff and the volume and pitch its callers pass, so the wire holds the index, the place,
the volume and pitch (clamped to the entry's range) and the sender's table digest; a receiver whose own digest differs
drops the sound `[?]`. A table that cannot be read yet is tried again at the next need, and until it builds a peer sends
nothing and drops what it receives.

The players' own sounds are one table in that module (`kPlayerSounds`): one row a path, with every caller that plays it
(a held item, the player's body, a mined or dialled thing, a scrubbed decal) and the ranges widened to hold their calls. No
row's volume is above 1, whatever its own player hears `[?]`. A small sound (a tick, a click, the crank, batteries, a
drink, a tin) takes the near falloff instead of `att_default`, which carries past a building: full within 3 m, silent past
20 m `[V]` (`sound_drill`, part near). A sound the impact column names too keeps `att_default` `[?]`.

The cleaning sounds are two more callers on that table. A scrubbed grime decal's squelch (`grime_C::clean`'s `poop_Cue`)
is sent by the machine whose player cleaned it, since another peer takes the clean's dirt from the grime lane and never
runs `clean`. A cleaning item's use sounds are `PlaySound2D`, heard by its own player alone: the mop's and the sponge's
dip, the bucket's scoop, its water thrown out and its fuel poured (`wade_Cue`, `water_splash_Cue`, `poop_Cue`, `fuel1`).
A second pre hook sends one the item in this player's hand played, placed at the player. `[V]` on the fork's build of the same change: the host's five
strokes of a decal played on slot 1 five times; before, none; on ours a scrubbed decal's squelch played on both other
players. The dip is `[?]`: the fork's drill's sponge never dipped.
The 2D sounds of an act the host runs for a client (a cargo lift's button, a cremator's lever, an ATV wheel's bolt) are
played at the device, not in the host's ear (`sound_relay::RunForOther`; `[V]` `guest_act_sound_drill`: lift, lever and bolt).

A tool's use goes the same way: the welder, the saw, the toolbox and the tape, the toolgun, the soft gravity gun, the comet
rifle, the sonic gun, the garbage gun, a drink, a tin and the rest play `PlaySound2D` too, and each sound is one more held
item's row of the table. The coin gun's coin is left out: a client's sale is the host's, and the seller's coin is played by
`coop/items/coingun_sync`.

The player's body plays its falls, its knock-down, its drowning, its burns and its armour's blows in 2D too: that hook
sends them the same way. Its steps and its controls stay its own.

A thing in the world a player works on plays to that player in 2D too: a mined coal vein or crystal, a safe's dial, an ATV
mended, fuelled or fitted with a battery, a grill lit, fuel poured into a lamp, a torch or a bottle, a tin opened or eaten
where it stands, a salt lamp licked. That hook sends theirs placed at the thing (`g_deviceClasses`, subclasses too; `[V]`
`sound_drill`, part repair). A safe door's swing is not sent, and an ATV's own switches stay the rider's.

A 2D sound the game plays while the host runs a client's verb inside a `requester_feedback::Scope` is not the host's own,
so this hook does not send it: that lane sends it to the asker. A grill a client lights is such a verb; a sound of a thing
on that list also plays at the thing on the host and goes to the other clients (`OnAskersSound`; `[V]` part grill).

A client's sound is an ask, not a state: the host judges it (`coop/world/sound_judge`) before any peer plays it. The
entry must be a player's own sound, its melee hit, its scrub, its held item's use, its body's or a device's (a knock, a bell or a spark is
refused whatever the client names), the sender needs a body on the host within a melee swing's reach of the place named
(500 cm and the authority's allowance for the puppet's lag), and each client holds a budget of eight asks refilled at
four a second. Each refusal is counted by reason. The host then plays the sound and sends it to every client but the
asker; its own sounds go to every client. A client's own copy of the knocker or the church plays nothing, so the host's
sound is the only one it hears, and its relayed play has no Blueprint caller, so nothing echoes `[?]`. The sparks a
lightning analyzer throws over its point before it strikes are one more sound of the host's world
(`lightningHeightAnalyzer_C`, fifty in seven seconds), and each log line about them is said at most once in ten seconds,
the rest counted `[?]`. The wandering church (`church_C`) is on the list as the host's world: its tick moves it, unseen,
to a random place on the navigation mesh and rings its bell there. The drill is `coop/dev/sound_drill` (`sound_drill`, a
list of parts run in one launch: a crowbar hit, the knock, a scrubbed decal's squelch, a saw's stroke, a small sound at
the near falloff, a drowning breath, a struck crystal, a mended ATV, a lit grill, and a far, a church-bell and a past-the-table sound the host must
refuse); the row `sound_table_red` changes a peer's table for its reds. `[V]` every part passed with three
players. A real fall, a coal vein, a safe's dial, poured fuel, an eaten tin and a salt lamp have not been played: their sounds are only found in the table `[?]`.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a player's own sound: a melee hit, a scrub, a held item's use, its body's, or a thing's it works on | the player's act; the host judges a client's | sent by the machine whose player made it; a client's is played by the host and sent to the other clients |
| the host world's sounds: the knock, the bell, the sparks | the host | sent by the host; a client's own copy of the knocker or the church plays nothing `[?]` |
| the sound table | each peer, built alike | a digest of its names, taken without case; a receiver whose own digest differs drops the sound `[?]` |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `SoundAt` | either role; the host judges a client's and sends it to the other clients | a sound's index in the sound table, place, volume and pitch, and the sender's table digest |

## Late join

A sound is a one-shot, so a joining peer has nothing to be given: a sound it missed is gone, as it is for a player who
was not near.

## Known limits

| Limit | Evidence |
|---|---|
| Whether a client's puppet in the vent trips the host's knocker is not measured | `[?]` |

## Code map

| Concept | Files |
|---|---|
| sounds played at a place | `coop/world/sound_relay`, `coop/world/sound_catalog`, `coop/world/sound_judge`, `ue_wrap/world/physsound_table`, `ue_wrap/core/object_path`; `coop/dev/sound_drill` |
