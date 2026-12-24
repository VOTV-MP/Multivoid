// coop/creatures/creature_show_looks.cpp -- see creature_show_looks.h.

#include "creature_show_looks.h"

#include "coop/creatures/creature_show_wire.h"
#include "coop/net/net_clock.h"
#include "creature_look.h"

namespace coop::creature_show_looks {
namespace {

namespace N = coop::net;
namespace B = coop::npc_mirror_brain;
namespace W = coop::creature_show_wire;

}  // namespace

bool Send(void* creature, uint32_t eid, const B::Family& family, int slot, bool all, Told& told, const Way& way) {
    bool gone = true;
    for (size_t i = 0; i < family.lookCount && i < N::kCreatureShowLooks; ++i) {
        const B::Look& look = family.looks[i];
        int32_t value = 0;
        if (!coop::creature_look::Read(creature, look, value)) continue;
        const uint8_t bit = static_cast<uint8_t>(1u << i);
        if (!all && (told.sent & bit) && told.values[i] == value) continue;
        if (value < look.min || value > look.max) {
            way.invalid();
            continue;
        }
        const N::CreatureShowPayload p = W::Look(eid, way.tag, static_cast<uint16_t>(i), value);
        if (!way.bucket.Take(way.budget, coop::net::NowMs()) || !way.put(p, slot)) {
            if (slot < 0) told.sent &= static_cast<uint8_t>(~bit);  // read again, and sent to all
            gone = false;
        } else if (slot < 0) {
            told.values[i] = value;
            told.sent |= bit;
        }
    }
    return gone;
}

}  // namespace coop::creature_show_looks
