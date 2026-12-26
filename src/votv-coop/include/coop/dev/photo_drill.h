// coop/dev/photo_drill.h -- [dev] the shared photo album and the Photography Plus progress between a host and a client.
//
// `photo_drill` on or red, on both peers. Without Photography Plus on a peer only the album is judged.
//   BOTH   -- a made picture is appended as a camera's would be (the lane is told a camera is about to append, as its watch
//             tells it), each before it sees the other's; and an entry is added to one of the mod's lists.
//   CLIENT -- once the host's picture is here: writes a value that is the host's alone and waits for the host's to come back,
//             buys a page of the mod's shop, and deletes the host's picture.
//   HOST   -- PASS when its world holds the client's picture under the client's number, both list entries, the page bought at
//             its price, the forbidden value as it was, and its own picture gone.
// A picture replaced or refused under its number is a FAIL on the peer that sees it, at once. A time bound says only INVALID.
// Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::photo_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::photo_drill
