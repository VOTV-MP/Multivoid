# The laptop's photo album

The laptop's photographs are one album for every player. A picture anybody takes stands in everybody's laptop under one
number and in the host's save, a deleted one is gone for all, and a printed photograph shows the same picture to
everyone. A host alone plays the game as it is. How a camera's flash and shutter are shown is on [props.md](props.md).

## What the game does

A camera's `photo` on the gamemode renders its view and appends the picture in one script run: the JPEG's bytes (704 by
576, quality 85) to `saveSlot.photos` and its texture to the gamemode's `photos`, then `ui_laptop_C::genPhotos` builds
the page. The laptop's delete button empties the entry in both arrays, in place, and builds the page. A print copies the
bytes to `saveSlot.photos_phys` and makes a `prop_photo_C` that holds the entry's number as `index`: the fax copies at
the click and prints later, the instant camera prints the album's last picture a moment after its click. So a number
names one picture for the life of a save, and each player's own game would give the same number to different pictures.

## One album

- **Numbers.** A peer's own picture takes a number with `number % 16 == slot`, the host being slot 0. Just before its
  camera appends, a peer with company fills its album with empty entries, which are what a deleted picture leaves, up to
  its own next number. A host alone fills nothing. A joiner is told where the host's album ends.
- **What a player did** is read from the game's own calls: the page's rebuild says what is new or gone, the print button
  and a printed photograph's `loadImage` say what was printed. Nothing is compared on a clock.
- **What is sent.** Each peer keeps, for each other peer it talks to, what it owes it by number: the picture, that it was
  printed, that it was deleted. Pictures cross one at a time on the bulk transfer's Album type, and the words about a
  number go after its picture, printed before deleted. A picture deleted before it started is not sent, unless it was
  printed. The host passes a guest's picture and words on to the other guests.
- **Arrivals** are written one a tick, decoded by the game's own `BytesToImage`. They wait while this player's instant
  camera is between its click and its print, which reads the album's end.
- **A print** fills `photos_phys` from the picture, or from the bytes of a picture deleted a moment before, and every
  print of that number standing here loads its image again. A guest's own printed photograph goes to the host as a drop
  intent with its record, and the host's copy of it stands for everyone.

## What the host takes from a guest

A guest's picture must stand under the guest's own number, be at most 512 KiB, walk as a picture of the camera's size
in the encoder's layout, and begin with exactly the bytes the host's own encoder writes before a picture's scan, so its
tables and dimensions are the camera's. A number that already holds a picture or a printed copy is answered with what
the host has there, which overwrites the guest's. Pictures and words are paced. The host takes no new picture from a
guest while two of that guest's wait to be written; pictures already on their way then still come, no more than the
pace's burst, and a picture that has crossed is not refused for it. Refusals are counted and said in summed lines; the
sender keeps its own copy. The host's own pictures are never refused: they are the game's.

Guests add to the album while it holds fewer than 256 pictures and fewer than 32 MiB of them, the host's own counted,
and under 32768 numbers. Past that the guest sees "The album is full: this picture stays on your computer only". Printed
copies have 32 MiB of their own, the host's counted: a guest's print past it is not copied into the host's save, and no
print takes the pictures' room.

When nobody else is connected, the host cuts the empty entries at the album's end, those with no picture, no printed
copy and no standing print: once it has read its world's album, and when the last guest has left. So the numbers at the
end come back at the next of those two moments after the newest pictures are deleted. The number of a printed picture
stays used for the life of the save, and so do the ones before it; the host paces how fast a guest lengthens the album.

## Joining in the middle

A joiner's save holds the album of the save's cut. At its world-ready the host tells it where the album ends and sends
what changed since: the pictures taken, the prints, the deletions. The cut is kept until that player leaves, so a second
world-ready of the same player is answered with the whole difference again. A joiner that loaded an older save of the
host's empties its album and is sent all of it.

## Limits

- Past the album's room a guest's picture stays on that guest's computer, and a guest who took more than 16 pictures past
  a full album shares again only after its next join.
- Any player may delete any picture, the host's older ones too, as on one laptop they share.
- A guest's picture that has not crossed when that guest leaves is lost.
- A picture a joining player takes before the host's first word about the album has come may be lost.
- The instant camera prints the album's last picture even when its click came too soon for a new one, the game's own half
  second: with others in the session that picture can be another player's.
- The host's mute covers voice, chat, names and SAT lines; it covers no drawing and no photograph.

A host and two guests played the drill through, a rejoin among it, and read one album at every step `[V]`. Not run in a
game: a full album, a joiner with an older save, the instant camera, a guest who leaves with a picture half way `[?]`.

## Where it lives

| Module | What it holds |
|---|---|
| `coop/photo/album_sync` | this peer's half: the watches on the game's calls, the arrivals, the words applied, the page |
| `coop/photo/album_ledger` | what a peer is owed and in which order, the waiting arrivals, the numbers, limits and paces; no engine, with a boot selftest |
| `coop/photo/album_send` | each peer's ledger, its streams and words, the bulk type and its sink |
| `coop/photo/album_host` | the host's judging of a guest's, the save's cut and what a joiner is owed |
| `coop/photo/album_header` | the host's encoder's header and the structure walk of a picture |
| `coop/photo/album_view` | what the drill reads, and its two knobs |
| `coop/dev/photo_album_drill` | the drill: a host and two guests, one of which rejoins ([testing.md](testing.md)) |
| `ue_wrap/devices/photo_album` | the game's arrays: read, filled, written, emptied, and the page and the prints refreshed |

The album is built on Kit1112's pull request #497.
