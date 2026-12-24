// coop/creatures/creature_show_looks.h -- the host's half of a family's looks (npc_mirror_families.h): what every guest
// was last told of a creature's rows, and their send. The copy's half writes them (creature_show_copy). Coop layer;
// game thread.

#pragma once

#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "npc_mirror_families.h"  // Family

#include <cstdint>

namespace coop::creature_show_looks {

// What every guest was last told of one creature's looks.
struct Told {
    uint8_t sent = 0;  // a bit per look's place that was broadcast
    int32_t values[coop::net::kCreatureShowLooks] = {};
};

// What a send takes from the host's half.
struct Way {
    const coop::creature_show_table::Lists* lists;  // the class's; null when not built
    coop::net::IntentBucket& bucket;  // the creature's budget of states
    const coop::net::IntentBudget& budget;
    bool (*put)(const coop::net::CreatureShowPayload& p, int slot);  // false: the send was refused
    void (*invalid)();                                              // a value outside its row's range was read
};

// The family's looks of `creature`, read now, in the table's order: the changed ones to every guest (`slot` -1), a
// token each, or all of them (`all`) for one token, to the guest of `slot` or behind a birth. False when one did not
// go; none after it was sent, and the caller reads the whole set again.
bool Send(void* creature, uint32_t eid, const coop::npc_mirror_brain::Family& family, int slot, bool all, Told& told,
          const Way& way);

// Whether the guests' copy of `creature` is made hidden: its family has a hidden look, and it reads hidden now.
bool HiddenOnHost(void* creature);

// The rows read since the last take and the time their sends took.
struct Cost {
    uint32_t reads = 0;
    uint64_t nanos = 0;
};
Cost TakeCost();

}  // namespace coop::creature_show_looks
