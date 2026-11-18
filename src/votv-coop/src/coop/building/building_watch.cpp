// coop/building/building_watch.cpp -- see coop/building/building_watch.h.

#include "coop/building/building_watch.h"

#include "ue_wrap/core/log.h"

namespace coop::building_watch {

namespace SG = ue_wrap::script_gate;

bool Drive(Set& set) {
    if (set.settled) return true;
    bool allRegistered = true;
    for (size_t i = 0; i < set.count; ++i) {
        Row& r = set.rows[i];
        if (!r.registered) r.registered = SG::WatchName(*r.fn, r.tag, r.pre, r.post);
        allRegistered = allRegistered && r.registered;
    }
    if (!allRegistered) return false;  // the gate refused one: asked again next tick
    // A name resolves when its class has loaded: asked on the class set's moves and for the load window after one.
    if (!set.latch.Due()) return false;
    SG::ResolvePendingNames();
    for (size_t i = 0; i < set.count; ++i)
        if (!SG::NameWatchSettled(*set.rows[i].fn, set.rows[i].tag)) return false;
    set.settled = true;
    for (size_t i = 0; i < set.count; ++i)
        if (!SG::NameWatchLive(*set.rows[i].fn, set.rows[i].tag))
            UE_LOGE("%s: the watch on %ls::%ls is dead (its class declares no such body)", set.who, set.rows[i].fn->Class(),
                    set.rows[i].fn->Name());
    return true;
}

}  // namespace coop::building_watch
