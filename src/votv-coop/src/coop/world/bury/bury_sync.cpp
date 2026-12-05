// coop/world/bury/bury_sync.cpp -- see coop/world/bury/bury_sync.h.

#include "coop/world/bury/bury_sync.h"

#include "coop/world/bury/bury_wire.h"

namespace coop::bury_sync {

void Tick() { coop::bury_wire::Flush(); }

}  // namespace coop::bury_sync
