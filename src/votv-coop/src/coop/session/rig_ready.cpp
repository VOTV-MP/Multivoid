// coop/session/rig_ready.cpp -- see coop/session/rig_ready.h.

#include "coop/session/rig_ready.h"

namespace coop::rig_ready {

// One object: Say is inline in the header and is called from many translation units, so a `static` there
// would be one list per unit.
subscription::SubscriberList<const char*> milestones{"rig_ready"};

}  // namespace coop::rig_ready
