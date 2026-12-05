// coop/world/bury/bury_sync.cpp -- see coop/world/bury/bury_sync.h.

#include "coop/world/bury/bury_sync.h"

#include "coop/world/bury/bury_choke.h"
#include "coop/world/bury/bury_wire.h"

namespace coop::bury_sync {

void Install(coop::net::Session* session) { coop::bury_choke::Install(session); }

void Tick() {
    coop::bury_wire::Flush();
    coop::bury_choke::Tick();
}

}  // namespace coop::bury_sync
