// coop/net/host_alone.cpp -- see coop/net/host_alone.h.

#include "coop/net/host_alone.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"

#include <string>

namespace coop::net {

bool HostAlone(const Session& session) {
    // Drill red (solo_trip_red=refuse): no host is alone, so both seams treat him as they treat a session with a guest.
    static const bool kRed = coop::config::ResolveEnum(coop::config_registry::rows::solo_trip_red) == "refuse";
    if (kRed) return false;
    return session.role() == Role::Host && session.connectedPeerCount() == 0 && session.pendingPeerCount() == 0;
}

}  // namespace coop::net
