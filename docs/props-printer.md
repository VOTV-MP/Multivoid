# The 3D printer and its printed objects

The printer (`3dPrinterAnim_C`) reads a model from the player's own disc, `<asset folder>\meshes\printer\<name>`, and at its
print's end spawns a `printedObject_C`, no `prop_C`, whose `load` reads that file again and destroys the object when it is
missing (VOTV-MP/Multivoid#49). The identity, birth and drop of the props themselves are on [props.md](props.md).

## What the lane does

The host prints what it wants: a client's `print` is cancelled on its copy and asked of the host (`PrintAsk`, 8 m).

The host's printer is the one author of a print. Its job is sent when its `print` has run (`PrinterJob`: the model, its
hash, bounds and print colour, and where the printer's mesh sits), its state about ten times a second while it runs
(`PrinterProgress`, an unreliable stream: the reveal, the height, the head and the mover), and its end with the object it
printed (`PrinterJobEnd`). A client's printer copy is parked for the session (its `ReceiveTick`, `finish`, `selectMesh` and
`print` are refused) and draws the host's job: it builds the printing mesh with the game's own `selectMesh` and `print` from
its own file when the hash is the host's, and writes the stream's state into the printer's own components. The head moves
between samples because the print is no function of time: its head follows waypoints one per tick and its length depends on
the host's frame times, so a start stamp and a rate would drift (MTA moves an object by a closed form instead,
`CPositionRotationAnimation.cpp:60-80`). A joiner is handed each running job with the printer's live state as its resume
fields. A job that began while no peer was connected is recorded when the first peer's world is ready `[?]`.

The host gives a printed object a keyless prop element, so the held-prop stream carries it, and sends its key, model, hash,
bounds, light, bites and rest when they change (`PrintedState`). A client spawns it or adopts its save-loaded copy by key.
The game's own `load` never runs on a client for the session: a save's printed object stays still and invisible until its
state arrives, and then it is built from the client's own file when the hash is the host's (`coop/props/printer_models`:
the model's files except `properties.cfg`, which the game rewrites). A client that lacks the model, or holds another copy,
gets a box of the host's bounds instead, with collision and physics on, in the printing mesh of the mirror and in the
object (`ue_wrap/engine/engine_procmesh`). Nothing swaps it for the real model in this lane: the bytes of a model are not
sent. A client's light is the state its own body left, told to the host (`PrintedIntent`), which sets it and sends it to
all, as the appliance lane does; its bite is told to the host the same way. The host tracks an object when the game's own
`load` or the printer's `loadFromPrinter` has built it, or at a joiner's world-ready for those built while no peer was
connected; a printed object's end is the death seam's. Only where each rests is still read, at 2 Hz: nothing announces a
body coming to rest.

Not measured `[?]`: a held throw, a client's light and bite, a differing copy's box and its collision, a joiner mid-print,
and what `alpha` does in the print material (`inst_3dPrint_pbr`).

## Who owns what

| State | Owner | Kinds |
|---|---|---|
| a print | the host | `PrintAsk` (a client to the host), `PrintReply` (the answer), `PrinterJob`, `PrinterJobEnd` (the host to all), `PrinterProgress` (the host to all, unreliable) |
| a printed object, its key, model, hash, light, bites and rest, or its end | the host | `PrintedState` (the host to all) |
| a client's light or bite on a printed object | the host judges | `PrintedIntent` (a client to the host) |
