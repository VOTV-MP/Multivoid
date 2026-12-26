# The photo album

The laptop's photographs are one album for every player. How a camera's flash and shutter are shown is on
[props.md](props.md).

## What the game does

A camera's `photo` on the gamemode renders its view and, some frames later, appends the picture to two arrays:
`saveSlot.photos` (the JPEG's bytes, 704 by 576) and the gamemode's `photos` (its texture). The laptop's page lists
them, its delete button empties an entry and leaves it in place, and a printed photograph (`prop_photo_C`) holds the
entry's number as `index`. So a number names one picture for the life of a save, and each peer's own game gave the same
number to different pictures.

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
