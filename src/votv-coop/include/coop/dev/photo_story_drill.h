// coop/dev/photo_story_drill.h -- [dev] what a client's player sets off in the Photography Plus mod happens for everybody.
//
// `photo_story_drill` on or red, on both peers, with Photography Plus on both.
//   HOST   -- writes a place for the photo task no table holds, stages a still delivery and a broken fax [dev writes], and
//             says PASS when its world has the loose camera, the mended fax and the mark of the delivery.
//   CLIENT -- its task must be judged by that place; a story switch it raises must be down the next second; it runs the
//             delivery's step and mends the fax, and must be shown both as shared props. A FAIL names each part that was not.
// red: coop/photo/photo_story does nothing, and the drill must FAIL. Past the bound a run is INVALID. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::photo_story_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::photo_story_drill
