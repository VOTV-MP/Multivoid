// coop/dev/end_drill_wire.cpp -- see coop/dev/end_drill.h: the guest's record of what arrived off the wire, the two
// destroys and the to-piles, in the order they arrived. The dispatcher tells it; a judge reads it from a mark.

#include "coop/dev/end_drill.h"

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/protocol.h"

#include <vector>

namespace coop::dev::end_drill {
namespace {

enum class Off : uint8_t { Entity, Prop, ToPile };
struct Wire { uint32_t eid; Off what; };
std::vector<Wire> g_wire;

}  // namespace

namespace detail {

size_t DestroyMark() { return g_wire.size(); }

uint32_t DestroysSince(size_t mark, uint32_t eid, bool prop) {
    const Off what = prop ? Off::Prop : Off::Entity;
    uint32_t n = 0;
    for (size_t i = mark; i < g_wire.size(); ++i)
        if (g_wire[i].eid == eid && g_wire[i].what == what) ++n;
    return n;
}

uint32_t PilesSince(size_t mark, uint32_t eid, bool& followed) {
    uint32_t n = 0;
    bool destroyed = false;
    followed = false;
    for (size_t i = mark; i < g_wire.size(); ++i) {
        if (g_wire[i].eid != eid) continue;
        if (g_wire[i].what == Off::Prop) destroyed = true;
        if (g_wire[i].what != Off::ToPile) continue;
        ++n;
        followed = followed || destroyed;
    }
    return n;
}

void ResetWire() { g_wire.clear(); }

}  // namespace detail

void NoteWireEntityDestroy(uint32_t eid) {
    if (detail::RunArm()) g_wire.push_back(Wire{eid, Off::Entity});
}

void NoteWirePropDestroy(uint32_t eid) {
    if (detail::RunArm() && eid != 0) g_wire.push_back(Wire{eid, Off::Prop});
}

void NoteWirePropConvert(uint32_t eid, uint8_t kind) {
    if (detail::RunArm() && kind == coop::net::propconvert_kind::kToPile) g_wire.push_back(Wire{eid, Off::ToPile});
}

}  // namespace coop::dev::end_drill
