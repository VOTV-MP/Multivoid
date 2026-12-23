// coop/dev/seated_view_drill.h -- [dev] what a player in an ATV's seat still sees of the others: the host reads its nameplates on
// foot, takes the seat of an ATV through the game's own verb, reads them again, pings the ground ahead and looks for its mark, gets
// off and reads them once more. The game hands the controller to the ATV for the ride, so the host's own body has none, and a
// plate or a mark projected through the body's controller is not made.
// `rig: VERDICT seated_view PASS|FAIL|INVALID`, said by the host; the client only has to be there.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::seated_view_drill {

// Game thread, every tick of a session; a latched read unless seated_view_drill is set. HOST only.
void Tick(coop::net::Session* session);

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::seated_view_drill
