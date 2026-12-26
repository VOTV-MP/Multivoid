// coop/dev/photo_trip_drill.h -- [dev] photographs taken in a dream and on another level, by a client, reach the base.
//
// `photo_trip_drill` on or red, on both peers, with Photography Plus on both.
//   BOTH   -- the level's way out is staged open for one call [dev writes] and the game paused, as it does before a travel:
//             once the pause guard has run, the mod must have noted the trip (the host's under its save, a client's under
//             the host's key).
//   CLIENT -- the file the mod would bring back is written, and the module's look is repeated: the picture must go in the
//             album. Then a picture is taken with the dreaming flag up, through the mod's own Handle Photo.
//   HOST   -- PASS when its album holds both pictures, its list one new entry for each and the quest's step is done.
// red: the mod is not told of the pause, and the drill must FAIL. A time bound says only INVALID. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::photo_trip_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::photo_trip_drill
