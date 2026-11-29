# Whiteboards

## Purpose

A whiteboard's drawing is the world's, on every peer: a stroke drawn on one peer shows on the others, and a peer joining
later sees the picture as it stands.

## How it works

A placed whiteboard is `prop_whiteboard_C`, whose `whiteboardobj` field is its drawing surface, the native `whiteboard_C`.
The surface owns the render target the player paints into and the game's own serialization of the finished picture:
`TextureToString` renders the target as base64 text, `stringToTexture` puts one back. The prop's `getData` banks that text
in the save slot, so the text is the picture's identity on both ends.

A player changes a board one way, a stroke: the surface's `initDraw(true, pen)` starts it, its tick draws while the
button is held (the wiper's pen rubs out the same way), and the board's `Release` ends it with `initDraw(false)`. The game
has no full clear: the board's sprint-use serializes the picture while the surface's `texstring` is empty, and nothing
fills it, so its `stringToTexture("")` branch never runs. The lane watches `initDraw` and sends the board's picture when
a stroke ends, once per stroke and on no timer; nothing else on the board is read or sent. Applying a picture is no
stroke, so it is never sent back. Strokes ended within 0.2 s of the last send go out together, once the gap has passed.

Each board has a revision on the host, one more for each change the host takes. A client's picture names the revision
its board showed when the stroke was drawn, and the client counts its stroke on by one, as the host will when it takes
it. The host takes the picture when the sender's body is within 8 m of the board, it is the sender's first in 0.1 s, it
was drawn on the host's current revision, and the host is not drawing on that board itself (a host stroke goes out on
the board as it stands, so a client change taken under it would be undone). A taken picture is applied on the host and
its bytes are sent to every other client with the new revision. A refused one is answered with the host's picture and
revision, which the sender's board takes: a stroke drawn on an older picture never undoes a change taken since, and the
sender's board goes back to the host's. The host's own stroke goes to every client with its next revision.

A host picture that reaches a client while it is drawing on the board (the surface's `Active`), or while a finished
stroke of its own is still to be sent, waits until that stroke ends. That stroke then goes to the host and the waiting
picture is dropped; the host's answer (the stroke taken, or the host's picture) is what the board shows next.

A board's picture is one blob of `BlobChunkPayload` parts, reassembled by the chunked lane's own assembler, which inflates
a deflated picture, drops a half-received one after 20 s and when its sender leaves.

## Who owns what

The host owns every board's picture and its revision, and decides the order of every change. Any player may draw; a
client's stroke reaches the others only when the host takes it (above), and a refused stroke is undone on its drawer's
board by the host's picture.

## Wire messages

| Kind | Direction | Payload | Meaning |
|---|---|---|---|
| `BoardImage` (366) | client → host, host → all | `BlobChunkPayload` | a board's picture: `[u64 board key][u32 revision][u32 length][base64 text]`; a client's names the revision it was drawn on, the host's the revision it is |

The key is FNV-1a 64 over the board prop's sync key, which a mirror shares with the prop it copies; a board whose prop has
no key yet is not listed until it has one (an object path differs between peers). A part is exact length; the lane
checks the header against the blob's size, rescans its boards once for a key it does not list, and drops a picture naming
a board the world does not hold. Never relayed past the host, never sent before the world is up.

## Late join

At its world-ready a joiner is sent every board's picture and revision, one blob each, before the props snapshot drains. A peer joining
mid-stroke sees the board as it stood at the last finished stroke.

## Known limits

- One picture per stroke, not a live line: the surface draws inside its own Blueprint tick (`lineTrace`, `transformPoint`,
  `makeTris`, `K2_DrawMaterialTriangle`), so replaying a stroke would re-implement that math. A stroke shows on the other
  peers when it ends, not while it is drawn, and the whole picture is re-sent each time.
- A picture past the chunked lane's ceiling (255 parts, deflated when it fits) is refused once and named in the log.
- A board keyed by its prop's sync key: a board destroyed and placed again is a new board to this lane.
- Two players drawing on one board at once do not merge: the host takes whichever stroke reaches it first on its current
  picture, and the other, drawn on the older picture, is refused, so its drawer sees the stroke vanish and draws it again
  on the host's picture `[V]`. A host stroke always stands; a client's stroke that arrives while the host is drawing on
  that board is refused.
- The host checks who drew and on which revision, not what was drawn: a picture is the whole board, so a client in reach
  and on the current revision could send any picture.

## Measured

`[V]` (on the fork's build, a fork-only probe, three peers): strokes drawn through the surface's own
`initDraw` and Release. Slot 1's stroke reached the host and slot 2, the host's reached both clients, slot 2 joining
later got the board's picture at its world-ready, and all three ended on the same picture with nothing sent afterwards.
The host's stroke landing inside a 25 s stroke of slot 1's was held on slot 1 (nothing applied while it drew), and slot
1's picture on release became every peer's. Sending on the stroke's end alone (the `initDraw(false)` watch, no timer),
the same run sent one picture for each of the four strokes, at its end, and none while a stroke was drawn (a 25 s stroke
of slot 1's included); all three ended on the same picture. With revisions (build 370): slot 1's first stroke was taken
as revision 1 and the host's stroke made revision 2; the host's next stroke (revision 3) landed inside a 25 s stroke of
slot 1's, which was drawn on revision 2, so the host refused it as drawn on an older picture and sent its revision 3
back, which slot 1's board took; slot 2 joining later got revision 3, and all three ended on the host's picture.

## Code map

| Where | What |
|---|---|
| `src/ue_wrap/world/whiteboard.cpp` | the props and surfaces, the picture's read and write |
| `src/coop/world/whiteboard_sync.cpp` | the stroke trigger, the blob send, the host's judge and relay, the held picture, the join replay |
