// coop/props/prop_act_destroyed.cpp -- see coop/props/prop_act_destroyed.h.

#include "coop/props/prop_act_destroyed.h"

#include "coop/net/session.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop::prop_act_destroyed {
namespace {

namespace R = ue_wrap::reflection;

constexpr size_t kRing = 4;   // the props a slot's commits ended that DestroyedFor still answers for

struct Ended {
    uint32_t eid = 0;
    std::wstring cls;
    ue_wrap::FVector at{};
};
struct Ring {
    Ended ended[kRing];
    uint8_t next = 0;   // the entry the next record overwrites: newest over oldest
};
Ring g_rings[coop::net::kMaxPeers];

bool InRoster(uint8_t slot) { return slot >= 1 && slot < coop::net::kMaxPeers; }

}  // namespace

void Note(uint8_t slot, uint32_t eid, void* actor) {
    ue_wrap::FVector at{};
    if (!InRoster(slot) || !actor || !ue_wrap::engine::TryGetActorLocation(actor, at)) return;
    Ring& ring = g_rings[slot];
    Ended& e = ring.ended[ring.next];
    ring.next = static_cast<uint8_t>((ring.next + 1) % kRing);
    e.eid = eid;
    e.cls = R::ToString(R::NameOf(R::ClassOf(actor)));
    e.at = at;
}

bool DestroyedFor(uint8_t slot, uint32_t eid, std::wstring& cls, ue_wrap::FVector& at) {
    if (!InRoster(slot) || eid == 0) return false;
    for (const Ended& e : g_rings[slot].ended)
        if (e.eid == eid) {
            cls = e.cls;
            at = e.at;
            return true;
        }
    return false;
}

void Clear(uint8_t slot) {
    if (!InRoster(slot)) return;
    for (Ended& e : g_rings[slot].ended) e = Ended{};
    g_rings[slot].next = 0;
}

}  // namespace coop::prop_act_destroyed
