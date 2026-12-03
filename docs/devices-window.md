# The bay window

The base's bay window keeps its grime as a picture. The dabs that clean it and the dirt splotches that soil it reach
every peer as they land, as a few bytes each, and the host's picture goes out only for what those cannot carry.
The other windows' single dirt value is on [devices.md](devices.md).

## What the game does

The bay window (`d_window_C`, one in the world, with no save key) draws its grime into a 1645x512 render target. Its
begin play sets a looping 120 s timer on `dirtify`, which runs `dirty`: a splotch of `mat_cleanbrush_glassdirt` at a
random place, size and angle, refused while a stroke session is open or a signal plays. A sponge or mop that touches
the glass (`cleanPhys`, through a thrown sponge's `cleanball_C` too) or a `cleanAtPoint` draws a dab of the sponge's
brush: it stores the dab's corner in `A`, opens the window's canvas session through its `Canvas` event (`cv`; the
session closes itself 0.25 s after the last dab) and draws with `UCanvas::K2_DrawMaterial`. `getCode` encodes the
target (format 2, quality 90; about 260 KB); the gamemode saves it as the save slot's `windowShitBytes`, and its load
hands it to `setCode`. Each peer's timer drew its own random splotches, so every peer had its own grime to clean.

## How it works

The dabs (`coop/interactables/window_stroke_sync`): a stroke reaches `cleanPhys` through a script call no hook here
carries arguments for, so the dab is observed at its native draw instead: a `K2_DrawMaterial` whose calling frame is
the window with its session open, which the splotch cannot be, since it refuses to run then. The stroking peer sends
the dab's pixel, its edge and the brush's opacity and colour (`WindowStroke`); every other peer draws the same dab
through the window's own `Canvas` event with a brush material the mod owns, and the host relays a client's dab. A dab
with no sponge in its player's hand (a thrown sponge's) is not sent; on the host its place goes to the grime lane.

The splotches (the same lane): a client's `dirtify` is refused, so only the host's timer draws them. A splotch is one
draw of the window's own material `mat_cleanbrush_glassdirt`, square (10 to 200 px), at a random place and rotation,
and nothing else about it is random. A native pre-hook on the same `K2_DrawMaterial` reads the draw's own parameters
when the window's `dirty` issues it, and the host sends its place, size and rotation (`WindowSplotch`, 16 bytes); every
client draws the same splotch through the window's `Canvas` session, in order with the dabs it replays.

The picture (`coop/interactables/window_dirt_sync`): a joiner gets the host's whole picture, its own `getCode`, at its
connect (`WindowImage`, in parts). After that the picture goes out only for a dab no message carried. Such a dab marks
its square on the host; once they stop for 1.5 s (at most once a second), the host sends the 128 px tiles those squares
touch (`WindowTile`): each tile is copied out of the window's target into one of the tile's own size and encoded as
`getCode` encodes the whole (`TextureRenderTarget2DToBytes`, JPEG, quality 90). When the tiles are more than half the
window, the whole picture goes instead. A client draws a picture or a tile over its part of the target inside the
window's own `Canvas` session, as a dab is drawn, in arrival order, once its own player's dabs have stopped for 0.6 s
and no session is open.

Never `setDraw`, `endDraw`, `setCode` or `dirty` from outside: the session belongs to the window, and an outside
`endDraw` (`setCode` runs one of its own) deletes the world canvas the game's own next dab draws into
(`ue_wrap/devices/window_canvas`).

## Who owns what

| State | Owner | How it crosses |
|---|---|---|
| a dab | the peer whose sponge drew it | `WindowStroke`, the host relaying a client's |
| a splotch | the host | `WindowSplotch`: its place, size and rotation |
| a dab no message carries | the host's window | `WindowTile`: the tiles it touched |
| the window's picture | the host | `WindowImage` to a joiner, or when most of it changed at once |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `WindowStroke` | any peer to the host, the host to all | a dab: its corner, its edge, the brush's opacity and colour |
| `WindowSplotch` (367) | the host to all | a splotch: its top-left pixel, its edge and its rotation |
| `WindowTile` (368) | the host to all (chunked) | one 128 px tile of the picture: `[u16 x][u16 y][u16 w][u16 h][JPEG]` |
| `WindowImage` | the host to all, or to a joiner (chunked) | the window's whole picture, in parts of 50 KB |

## Late join

A joiner's save carries the window as the host last saved it; the host's connect replay sends the picture as it is.

## Measured

`[V]` (on the fork's build, a fork-only probe, three peers): the host's six splotches
went out as one picture (259 KB) at once; slot 1's own `dirtify` and every later timer call on both clients were
refused; slot 1 drew the host's picture within 2 s, and slot 2, joining later, drew the picture at its connect. A
client's target does not hash as the host's sent bytes (its `getCode` encodes the drawn picture again), but slot 1 and
slot 2 read the same bytes once they had drawn the same picture. Five `cleanAtPoint` dabs of a sponge no one held, which
the stroke lane cannot send, went out in the host's picture 1.5 s after the last, and slot 1 drew it a second later.
The three peers' pictures, written to files at the end, show the same grime. Each send cost the host's tick 7 to 12 ms (the
target's read back).

`[V]` (the same probe, three peers on build 371, splotches and tiles): the host's six splotches went out as six
`WindowSplotch` messages and slot 1 drew each at the host's place, size and rotation, with no picture sent; a later
splotch of the host's timer reached slot 2 the same way. The five `cleanAtPoint` dabs of the unheld sponge went out as
6 tiles, 29 KB in all (4 to 5 KB each), where the whole picture is 259 KB, and slot 1 drew them. Every peer's final
picture, decoded and compared pixel by pixel with the host's, differed by 0.5 on average and 11 at most on a 0 to 255
scale (none by more than 24): JPEG's own noise between two copies.

## Known limits

A thrown sponge's dab on a client's window stays on that client: no message carries it to the host. A client's own dabs
drawn within 0.6 s before a picture or tile arrives are redrawn by it once the host has them. A joiner's picture costs
it about 260 KB; a tile about 5 KB; a splotch 16 bytes. A client's splotch and a dab it replays land in the host's order,
but a dab of its own drawn meanwhile may land on the other side of a splotch from where the host drew it.

## Code map

| Concept | Files |
|---|---|
| the dabs and the splotches | `coop/interactables/window_stroke_sync` |
| the picture and its tiles | `coop/interactables/window_dirt_sync` |
| the window's canvas, its picture | `ue_wrap/devices/window_canvas` |
