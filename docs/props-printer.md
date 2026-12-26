# The 3D printer and its printed objects

The printer (`3dPrinterAnim_C`) reads a model from the player's own disc, `<asset folder>\meshes\printer\<name>`, and at its
print's end spawns a `printedObject_C`, no `prop_C`, whose `load` reads that file again and destroys the object when it is
missing (VOTV-MP/Multivoid#49). The identity, birth and drop of the props themselves are on [props.md](props.md).

## What the lane does

The host prints what it wants: a client's `print` is cancelled on its copy and asked of the host (`PrintAsk`, 8 m).

The host's printer is the one author of a print. Its job is sent when its `print` has run (`PrinterJob`: the model, its
hash, bounds and print colour, and where the printer's mesh sits), its state about ten times a second while it runs
(`PrinterProgress`, an unreliable stream of one row per printer per datagram: the reveal, the height, the head and the
mover), and its end with the object it printed (`PrinterJobEnd`, sent at the printer's `loadFromPrinter` whose model data is
filled; a printer whose tick reads it idle with its job still recorded ends the job as gone, with no object). A client ends
its mirror once the object's `PrintedState` is applied or refused here, which reaches it before the end message. A client's printer copy is parked for the session (its `ReceiveTick`, `finish`, `selectMesh` and `print` are
refused) and draws the host's job: it builds the printing mesh with the game's own `selectMesh` and `print` from its own
file when the hash is the host's, else from the host's file written out, else it draws a box (also when that build made no
mesh), builds it again when the model's standing moves [?], and writes the stream's state into the printer's
own components, easing from one row to the next over the host's 100 ms period as MTA's vehicle interpolator does
(`CClientVehicle.cpp:3867-3900`). The head moves between samples because the print is no function of time: its head follows
waypoints one per tick and its length depends on the host's frame times, so a start stamp and a rate would drift (MTA moves
an object by a closed form instead, `CPositionRotationAnimation.cpp:60-80`). A joiner is handed each running job with the
printer's live state as its resume fields. The host's records follow the session, not a peer: a job that began while no peer
was connected is recorded at its print `[?]`, a printer found printing at a joiner's ready that the session never saw begin
is recorded then, and a record whose printer has stopped printing is ended, never handed on.

The host gives a printed object a keyless prop element. The drive stream and the syncer skip a class that is not a
`prop_C` (`prop_drive_host.cpp`, `prop_syncer_host.cpp`), so the host sends its key, model, hash, bounds, light, bites
and rest when they change (`PrintedState`); a hand's hold of it goes by the held-prop stream (the table below). A client spawns it or adopts its save-loaded copy by key.
The game's own `load` never runs on a client for the session: a save's printed object stays still and invisible until its
state arrives, and then it shows what the model stands as (`coop/props/printed_object_swap`): the client's own file when
the folder hash is the host's (`coop/props/printer_models`: the model folder's files except its `icon.png`, which the game
writes when there is none), else the host's file once written out, else a box of the host's bounds with collision and
physics on. The host takes a hash once, at the model's selection on a printer or at a printed object's first send, and only
while a peer is connected; a folder that gives none is read again at the next send [?]. The host makes one checked file of
each model a job or a printed object takes to a client, not of one only selected, and starts no queued one once its last
client has left [?], a client who said yes is sent it (`coop/printer_model/`) and writes it out into its own work folder, and the load then reads that folder
as the asset folder for its two readers alone (`ue_wrap/devices/asset_folder_scope`), with the game's hints of a failed
load cancelled and the printer screen's `createConfig` too, so no `properties.cfg` of it goes into the player's own
folder; while that screen still holds a host's model, after a mirror built from the host's file, its button writes none
either [?]. A client whose own folder is the host's is offered nothing, and the content list's end waits for that
check [?]. A client's light is the state its own body left, told to the host (`PrintedIntent`), which sets it and sends it to
all, as the appliance lane does; its bite is told to the host the same way. The host tracks an object when the game's own
`load` or the printer's `loadFromPrinter` has built it, or at a joiner's world-ready for those built while no peer was
connected; a printed object's end is the death seam's, and a record whose actor is gone with no word from it is dropped by
the rest read. Only where each rests is still read, as nothing announces a body coming to rest: one object per pump tick,
round-robin, none twice within 500 ms.

Not measured `[?]`: a held throw, a client's light and bite, a differing copy's box and its collision, a joiner mid-print,
a box turning into the model (held or not) and a copy made anew, a mirror built from the host's file or built again
mid-job, and what `alpha` does in the print material
(`inst_3dPrint_pbr`).

## Who owns what

| State | Owner | Kinds |
|---|---|---|
| a print | the host | `PrintAsk` (a client to the host), `PrintReply` (the answer), `PrinterJob`, `PrinterJobEnd` (the host to all), `PrinterProgress` (the host to all, unreliable) |
| a printed object, its key, model, hash, light, bites and rest, or its end | the host | `PrintedState` (the host to all) |
| a client's light or bite on a printed object | the host judges | `PrintedIntent` (a client to the host) |

## Decisions

- **A client's press prints.** The press is asked of the host (`PrintAsk`), which judges it by the node `multivoid.printer.use`,
  declared default granted, then the printer, the name, the asker's reach of 8 m, the asker's running job and the printer's
  state, and answers every ask with a `PrintReply`. "The host has not allowed you to use the printer" shows only when the node
  refuses. `busy` means one of two things: the host's, that the asker's slot already has a running job on any printer (a
  client holds one job at a time), and the client's own, that its earlier ask has not been answered or begun its job yet. A
  press on a printer that has no element id on the client is cancelled with "The host does not know that printer".
- **A client that lacks a model builds a box, and the box becomes the model.** A stand-in is a box of the host's announced
  bounds, on the printing mesh of the mirror and, with collision, on the printed object. On the printed object the host's file,
  once written out, takes its place on the same actor, so a hand keeps it; any other change (the player's content policy
  shut, another model) makes the copy anew once no player holds or carries it and nothing drives it, pose and velocities kept [?]. Changes are made one at a
  time, the nearest first: under the join cover one a tick, in play no sooner than 250 ms, or three times the last one's
  time, after it ended. A session loads at most 64 M texture pixels of the host's files (the player's own are not bounded), and a load that builds nothing leaves a box for the
  rest of the session [?]. The printing mesh of a mirror follows the same standing, and is built again ahead of the objects'
  changes when it moves [?].

- **A print a guest asked for takes the model's own settings.** The game has one printer screen for all printers and reads a
  chosen model's settings (physical material, lamp) by the printer that screen was last opened at. For an asked print the
  screen looks at the asked printer for the length of the call, then at the one it had (`ue_wrap/devices/printed_model`).
- **Texture smoothing may differ until the host loads his save.** The game's print sets the smoothing of every texture of
  a model, its load only that of the first section. A guest's copy is made by the load, so it looks as the host's own thing
  will after his next load.

## The second paths

| Verb | On a client | Why |
|---|---|---|
| a printer's `selectMesh`, `print`, `finish`, `ReceiveTick` | cancelled for the session (the press is the ask) | one author of a print: the host |
| a printed object's own `load` | cancelled for the session | the host's `PrintedState` expresses it: a box, or one load of a model on each actor |
| a printed object's light | the body runs on the pressing peer; the bool is sent (`PrintedIntent`) | the appliance lane's shape |
| a printed object's bite | the body runs on the pressing peer; the bite is sent (`PrintedIntent`) | `FoodBite` cannot cover it: `printedObject_C` is an `AActor`, not a `prop_food_C` |
| the mass removals, `broken`, `impactDamage`, `ignite` | not censused here `[?]` | no refusal of them is written in this lane |
| the host's own hint and debug box for a client's job (`addHint("Print error")` when a model fails to load there) | not censused `[?]` | the host's copy runs the job, so its UI writes run on the host; none is refused in this lane |

## What a prop lane does for a printed object

The host enrols a printed object as a keyless prop element at the printer's own spawn of it, so these lanes see an element:

| Lane | Fires | Basis |
|---|---|---|
| the element and its end | yes: the death seam sends `PrintedState` with op gone | `printer_sync` subscribes `printedObject_C` to the death seam |
| the drive stream and the syncer's claims | no | both refuse a class that is no `prop_C` descendant (`prop_drive_host.cpp` `Open`, `prop_syncer_host.cpp` `ResolveProp`) |
| the held-prop stream | yes, for the physics-handle grab | `local_streams.cpp` streams `grabbing_actor` whatever its class; the key reads `None`, so its element names it `[V]` (`late`) |
| the connect snapshot | skipped while the object's key reads empty (no identity); expressed when it reads one | `prop_snapshot.cpp` keyless branch `[?]` whether a printed object's `key` reads non-empty there, which would send it twice |
| one holder at a time | yes | `prop_hold_claim`: of two grabs that cross on the way, the host refuses the second `[V]` (`late` at 100 ms each way; `prn_hold_share`: neither hand keeps it). A copy another hand moves does not simulate, and the game's own grab then takes nothing `[V]` |
| a let-go, on every other peer | it falls there with the holder's velocity and keeps its collision, so any hand can take it next; the host's rest read then places every copy `[V]` (`late`; `prn_letgo_noquery`: no hand can) | `remote_prop.cpp` `OnRelease` |
| its holder leaves the game | it stays, and falls where the hand had it `[V]` (`late`; `prn_leave_consumes`: it is gone) | `remote_prop.cpp` `EndLeaversDrive` |
| a throw of it | not measured `[?]` | |

## The drill

`printer_drill` (`coop/dev/printer_drill`, both peers, a fresh host) needs the model folder `mvtest` in the rig's one asset
folder, the row `rig_asset_folder` (env `VOTVCOOP_RIG_ASSET_FOLDER`, the same path on both peers): each peer's game holds the
asset folder there after each of the game's two copies of it (the gamemode's begin play and `lib_C::setSettings`) and says
INVALID when it does not or the model is missing. The host starts its New Game with `new_game_rules=customContent=1`: the
Custom Content rule comes from the host's save, and every join, a rejoin included, brings it to the client as in play. Each arm
ends on `rig: VERDICT printer-drill PASS|FAIL|INVALID`.

| Arm | Green | Red |
|---|---|---|
| `host-print` | the client's mirror reads the host's reveal within 5 cm at the same sample number, and the client holds one product | `printer_job_off` on the host: no mirror at the first sample |
| `client-print` | the press is cancelled into an ask, the answer is `printing`, the host runs the job | `client-print-revoked`: the node withheld, `node-refused` and its hint |
| `stand-in`, `stand-in-differs` | the mirror and the product are boxes, and a trace from the client's player hits the product | `printer_standin_off` on the client: the trace passes through |
| `join-mid` | five samples after a rejoin the mirror reads the host's reveal within 5 cm | `printer_job_join_off` on the host: the joiner's mirror is empty |

`printer_model_drill` (`coop/dev/printer_model_drill`; its other arms are the row's help) has the arm `late`: a guest who
joined a host with no model gets a hint row and no window for a model printed afterwards, one row for two printed together,
the files at a yes in the window it opens itself, and no row after a No (red `content_late_row` on the guest: the second
model is not told); then the hold rules of the table above.
Run it with `net.fakelag_ms=100` on both, or the two grabs do not cross and it says INVALID.

"Exactly one product" has no red: the parked printer leaves no route to a job of the client's own.

## Follow-ups

- Widening the prop family so a printed object crosses as a prop of its own (an express message behind the spawn row), with the
  500 ms rest read measured against it.
- The desktop printer (`3dPrinter_desktop_C`) takes the same lane through its own change.
