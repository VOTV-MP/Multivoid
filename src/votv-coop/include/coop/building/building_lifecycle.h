// coop/building/building_lifecycle.h -- the building lane's session and its ends. The lane is the nail, wall,
// unfinished wall and poster pieces (coop/element/building.h), given Building rows on the host (building_enrol) and
// adopted by a joiner (building_adopt). A row ends with its actor (the death seam announces it) and with its world (a
// level transition is not announced, so the lane listens for the world's change) and its session; a row's end never
// destroys an actor, since the piece is the game's and a joiner's copy is its own. Game thread.

#pragma once

#include "coop/net/session_config.h"  // Role

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::building_lifecycle {

// Keep the session, listen for the world's change and for the end of a piece's actor. Called once when the subsystems
// are wired; idempotent.
void Install(coop::net::Session* session);

// The session while it is connected and holds `role`, else null.
coop::net::Session* ActiveSession(coop::net::Role role);

// The session ended: every row goes, the actors stay.
void OnSessionEnd();

// [dev] The building join drill's setting (ini building_join_drill / env VOTVCOOP_BUILDING_JOIN_DRILL), read once: Off,
// Green (judge the join as built), or a red that skips one step of it: EnrolOff (the host makes no rows), AdoptOff (the
// joiner binds nothing), GoneOff (the host names nothing gone).
enum class Arm : uint8_t { Off, Green, EnrolOff, AdoptOff, GoneOff };
Arm DrillArm();

}  // namespace coop::building_lifecycle
