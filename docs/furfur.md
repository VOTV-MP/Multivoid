# The Furfur

The Furfur (`wendussy_C`) stands for every player but reacts to one alone, the player it haunts,
and fades by that player's sight alone. Its graph reads "the player" through player 0's camera, so
the host chooses whom each one haunts, met at its first `move`, `appear` or `disappear`, and answers
its camera reads with that player's body (`coop/creatures/served_player`, the camera seam). The
natural one picks a random living player who is awake each time it hides, and another at a `move`
when its player sleeps; with nobody awake it is the host's. A wend skull's ten haunt its burner: the
client whose light the host ran on it, the player whose press started its microwave, the player
dragging or holding it, or the client whose release last put it down; the nearest living player when
none is known. A showing keeps its player until its `disappear`; when that player leaves, dies or
has no body here, the host runs out its timer and the graph ends it `[?]`.

## What a guest sees

For a guest, the graph's two rendered reads are answered by the guest's aim: its sight test keeps
the Furfur while the guest has had it within 60 degrees in the last half second, and its
`disappear` reads it as unseen, so the host bears no dreamer for it (`coop/creatures/furfur_gaze`).
Every world-ready client is sent each showing and vanishing; its copy shows or fades, and the
copy's head follows the haunted player, as the host's does (`coop/creatures/furfur_copy`). A
client's copy never runs its own `move`, `appear` or `disappear`, and neither does the Furfur the
map places in every game (the host's crosses as a copy). The nightmare after it is the haunted
player's alone: a guest that saw its Furfur fade dreams its dream (`coop/creatures/furfur_dream`),
and the host's own dreamer is not sent to the guests `[V]` (`furfur_drill`, arms `seen` and `own`).

## The toilet at 03:33

The one a toilet bears at 03:33 stands on every screen and is its sitter's. The host's own is the
game's. A guest's game is refused the birth and asks the host, which takes it from a living guest
beside that toilet, within a minute of 3:33 on its own clock, once in 180 s, and bears it with that
player haunted (`coop/creatures/furfur_toilet`) `[V]` (`furfur_drill=toilet`, three players). A host with no guest plays the single-player
Furfur.

## Who owns what

| State | Owner | The others |
|---|---|---|
| which player a Furfur haunts, its showing and vanishing | the host | told to every client; a client's toilet use at 3:33 is a request |

## Wire messages

| Message | Direction | Carries |
|---|---|---|
| `ToiletScareAsk`, `FurfurState` | a client to the host; the host to all and to a joiner | the key of the toilet a client used at 3:33; a Furfur's id, place and haunted player, that it shows, or that it vanishes and whether that player saw it |

## Late join

A joiner's copies of the Furfur stay hidden, since no copy runs its own `move` or `appear`, until the host sends the ones
that show; a state that lands before its copy is held until the copy resolves. A joiner during a toilet Furfur's fade, about
a second, sees none; its bones and totem come by their own lanes `[?]`.

## Known limits

| Limit | Evidence |
|---|---|
| While the host sleeps no Furfur moves, a guest's included: the graph's `move` reads the gamemode's sleep flag, which is the host's | `[?]` `wendussy_C`'s `move` |

## Code map

| Subject | Files |
|---|---|
| the Furfur | `coop/creatures/furfur_haunt` with `furfur_gaze`, `furfur_copy`, `furfur_dream` and `furfur_toilet`; `coop/creatures/served_player` (its camera and look records); `ue_wrap/actors/furfur`; `coop/dev/furfur_drill` |
