// coop/net/host_alone.cpp -- see coop/net/host_alone.h.

#include "coop/net/host_alone.h"

#include "coop/net/session.h"

namespace coop::net {

bool HostAlone(const Session& session) {
    return session.role() == Role::Host && session.connectedPeerCount() == 0 && session.pendingPeerCount() == 0;
}

}  // namespace coop::net
