// coop/building/building_session.h -- the session the building lane's files ask. A leaf: it includes nothing of
// coop/building, so any of them can ask it. building_lifecycle::Install gives it the session. Any thread.

#pragma once

#include "coop/net/session_config.h"  // Role

namespace coop::net { class Session; }

namespace coop::building_session {

void Keep(coop::net::Session* session);

// The session while it is connected and holds `role`, else null.
coop::net::Session* ActiveSession(coop::net::Role role);

}  // namespace coop::building_session
