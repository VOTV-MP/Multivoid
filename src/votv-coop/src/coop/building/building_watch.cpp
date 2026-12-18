// coop/building/building_watch.cpp -- see coop/building/building_watch.h.

#include "coop/building/building_watch.h"

#include "ue_wrap/core/log.h"

namespace coop::building_watch {

namespace SG = ue_wrap::script_gate;

void Register(Set& set) {
    if (set.tried) return;
    set.tried = true;
    // A refusal is final for this game build: one attempt per row, the outcome said once.
    size_t refused = 0;
    for (size_t i = 0; i < set.count; ++i) {
        const Row& r = set.rows[i];
        if (SG::WatchName(*r.fn, r.tag, r.pre, r.post)) continue;
        ++refused;
        UE_LOGE("%s: the watch on %ls::%ls was refused by the script gate", set.who, r.fn->Class(), r.fn->Name());
    }
    if (!refused) UE_LOGI("%s: %zu watches registered", set.who, set.count);
}

}  // namespace coop::building_watch
