// coop/dev/photo_album_drill.h -- [dev] the drill of the laptop's shared photo album (coop/photo). The host alone puts
// a fax down, which a fresh game has not, and takes two photographs; then the host and two guests take, print and
// delete by the game's own calls, and guest two leaves and rejoins; at the end both guests leave and the host, alone
// again, cuts the album's empty end. A step is judged at one event: every guest's ledgers are empty and no arrival
// waits, then the host's are, then each guest reports what it reads behind the host's own words on the same ordered
// lane. One verdict, said by the host, `rig: VERDICT photo-album`; the first step that fails or cannot be measured
// ends the run, and a time bound only says INVALID. Red arms: album_numbers_off (every peer), album_print_off,
// album_fax_off, album_order_off (the guests), album_join_off, album_header_off (the host).
// Run: photo_album_drill=1 on all three (--clients 2), album_hold_streams=1 and album_forge_header=1 on the guests, and
// --client-after "[PHOTO-ALBUM-DRILL] the host alone is done" --rejoin --rejoin-role client2
// --rejoin-marker "[PHOTO-ALBUM-DRILL] guest two may leave now" --rejoin-when "[PHOTO-ALBUM-DRILL] guest two is away".

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::photo_album_drill {

bool IsEnabled();

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// The session's end: the run starts over in the next. A host whose last guest left keeps its run.
void OnDisconnect();

}  // namespace coop::dev::photo_album_drill
