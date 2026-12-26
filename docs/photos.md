# The photo album and Photography Plus

The laptop's photographs are one album for every player, and the progress of the Photography Plus mod, when it is
installed, is one for the base. How a camera's flash and shutter are shown is on [props.md](props.md).

## What the game does

A camera's `photo` on the gamemode renders its view and, some frames later, appends the picture to two arrays:
`saveSlot.photos` (the JPEG's bytes, 704 by 576) and the gamemode's `photos` (its texture). The laptop's page lists
them, its delete button empties an entry and leaves it in place, and a printed photograph (`prop_photo_C`) holds the
entry's number as `index`. So a number names one picture for the life of a save, and each peer's own game gave the same
number to different pictures.

Photography Plus (read at version 1.0.3) builds on those numbers. Its `pplus_SaveData_Handler_C` keeps every fact it
remembers as a named value, written through one function, `SetModdedVariable`; its `ModActor_C` holds copies of many of
them. Lists of picture numbers say which picture answers which task and which page of the bestiary. Each day its actor
draws a photo task, pays for delivered ones, mails letters and moves its own stories on, and every peer's copy did all
of it for itself.

## The album

`coop/photo/album_sync` compares the album with what it last saw, four times a second. A picture this player's game
added goes to the host on the bulk transfer's Album type, and the host's to every client; the host relays a client's to
the others.

- **Numbers.** Two players may photograph at once. Each peer takes only the numbers with `number % step == slot`, the
  step the host's word, and pads its album with empty entries, which are what a deleted picture leaves, just before its
  camera appends.
- **The host judges.** A client's picture must pass the structure walk every custom picture passes, at the camera's size
  and under 2 MB. A number already taken is answered with the host's own picture of it.
- **Deletions** are asked of the host, which empties the entry and tells everyone.
- **A joiner's** save holds the album of the save's cut; at its world-ready it is sent what was taken or deleted since.

An arriving picture is held while a photograph of this player's own is being taken, since both the game and Photography
Plus read the album's end to learn its number.

## Photography Plus

`coop/photo/photography_plus_sync` sleeps when the mod is absent. With it, the host's copy runs the story and a client's
does not: the daily and weekly steps, the rewards, the letters, the drone's check of delivered photographs, and the
starts of the mod's own events are refused on a client at the script-body gate.

What a client's player does is still noted by the client's own copy: a picture recorded for a task, a bestiary page, a
purchase. The lane sees the write and sends the host that change alone: an entry added to a list or taken from it, a
flag, a number. The host applies it to its own value and sends everybody the result, so two players' entries both stay.
A purchase is charged to the shared balance by the host, at the price the shop page itself shows. A change the host
refuses is put back on the client that made it.

The mod keeps its progress in a save file of its own beside the game's. A client's is not written during a session, as its
world save is not, so its own game's progress stays as it was.

Which value is whose is a table in `coop/photo/photo_progress_wire`. A player's own are the hints they were shown, their
camera's settings and what the mod keeps in a file of its own for them. What the host's drone is carrying is the host's
alone. A value the table does not name is the host's on every peer.

### What a client's player sets off

Some of the mod's steps start where a player looks or presses and make or remove things of the world: a still delivery
comes loose, a paper unfolds, a camera cuts the power. A client's copy ran them for itself, its new props were dropped as
no player's births, and the mark that the step was done was shared, so the real things never came. `coop/photo/photo_story`
refuses those steps on a client and asks the host for them by name; the host runs them on its own copy, and the props, the
letter and the power reach everybody by their own lanes. A thing a player makes by hand with one of the mod's tools (a
mended fax, a camera put in a false one's place, an opened bottle, a certificate off its board) is that player's birth and
crosses as one.

The `ModActor_C` also starts story events from its own tick, where there is no function to refuse: a client keeps down the
four switches that tick reads. And what the laptop's camera page measures the day's task against is in no saved value, so
the host sends it beside them, and a client holds it in place.

### A photograph sold while an order waits

The mod notes a counted photograph aboard at take-off and pays when its loop, four times a second, finds the drone idle.
The drone's sale is idle only until its own `checkOrders`, in the same call, takes the next order, so with one waiting the
mod missed the sale and paid flights later. `coop/photo/photo_delivery_hold` refuses the host's `checkOrders` while the mod
waits, and asks it again once the mod is done or after three seconds.

### Photographs from a dream and from another level

A dream is a place in the same world: its photograph takes the album's and the lists' way like any other. The one taken on
another level is the mod's own business across two saves, and `coop/photo/photo_trip` keeps it whole in a session: the mod
is told of the pause that `pause_guard` undoes, a client's trip is noted under the host's key, and back with that host the
client adds the photograph as its own. The travel itself still ends the session, so a host who goes takes the lobby down.

## Known limits

- The mod's events (its booth visitors, its cursed pictures, the kerfur's steps) start on the host only, and what they
  show stays on the host's screen: their actors are not mirrored.
- Those events look for the host's player alone, so a client's coming near starts none of them.
- A paper a client unfolds counts as the host's for the achievement and for what the mod keeps across a player's saves.
- The mod's terminal commands are cheats of its author's: what a client's makes stays on that client.
- A photograph a client prints on the fax is not shared; the game's own print is no player's birth yet.
- How full the mod's self-filling fuel can is stays each copy's own count: `item_contents` keeps the game's own cans.
- A host without Photography Plus keeps no progress, and a client that has the mod then sees its own copy's steps
  refused.
- Values are matched by the names of version 1.0.3; a renamed one is the host's until the table learns it.

## Proof

`photo_progress selftest` runs at every session start. `photo_drill=on` on both peers (`coop/dev/photo_drill`) adds a
picture and a list entry on both at once, writes a value the client may not, buys a page and deletes a picture, and the
host judges what its world holds. `photo_drill=red` takes the numbers away: both pictures take one number, and it must
fail. `photo_delivery_drill` sells a counted photograph with an order waiting, and its red holds nothing.
`photo_trip_drill` stages a trip's start and return and a dream's photograph on a client, and its red leaves the mod
untold of the pause.
`photo_story_drill` gives the task another place on the host, stages a still delivery and a broken fax there, and has the
client set one loose and mend the other; its red leaves all of it to the client's own copy.
