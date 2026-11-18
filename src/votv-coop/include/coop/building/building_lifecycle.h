// coop/building/building_lifecycle.h -- the building lane's session: the one place the lane holds the session it
// sends through, and the role reads its modules ask. The lane is the nail, wall, unfinished wall and poster pieces
// (coop/element/building.h), given Building rows on the host (building_enrol) and adopted by a joiner
// (building_adopt). Game thread.

#pragma once

#include "coop/net/session_config.h"  // Role

namespace coop::net { class Session; }

namespace coop::building_lifecycle {

// Keep the session. Called once when the subsystems are wired.
void Install(coop::net::Session* session);

// The session while it is connected and holds `role`, else null.
coop::net::Session* ActiveSession(coop::net::Role role);

}  // namespace coop::building_lifecycle
