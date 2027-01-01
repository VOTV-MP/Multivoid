// coop/creatures/creature_hit.cpp -- see coop/creatures/creature_hit.h.

#include "coop/creatures/creature_hit.h"

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/creatures/firetank_sync.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/reflection.h"

namespace coop::creature_hit {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;

namespace {

// The hitters delivered by their class's name, and whether a guest ever holds a copy of one.
struct NamedHitter {
    const wchar_t* cls;
    bool hasCopy;
};
constexpr NamedHitter kNamed[] = {
    // The Thunder Wisp's zap, which its mirror on a client never makes (its tick is parked there).
    {L"hoelUfoAttack_C", false},
    // The angry Easter bunny's laser, which no client makes: its fireLasers is refused there.
    {L"doohickeyLazer_red_C", false},
};

const NamedHitter* Named(void* actor) {
    if (!actor) return nullptr;
    const R::FName& name = R::NameOf(R::ClassOf(actor));
    for (const NamedHitter& h : kNamed)
        if (R::NameEquals(name, h.cls)) return &h;
    return nullptr;
}

bool g_devNameAll = false;

}  // namespace

bool IsCreature(void* actor) {
    if (!actor) return false;
    const EL::Registry& reg = EL::Registry::Get();
    const EL::ElementId eid = reg.EidForActor(actor);
    if (eid == EL::kInvalidId) return false;
    const EL::Element* el = reg.Get(eid);
    return el && coop::npc_mirror_brain::CarriesFamily(*el);  // an Npc, or a family's own prop
}

bool IsDelivered(void* actor) {
    if (coop::firetank_sync::IsFlame(actor)) return true;  // a Firetank's flame, whose copy burns nobody
    if (ue_wrap::ambient_creature::IsWalker(actor)) return true;  // a prop, not an Npc, and its copy's timers are off
    if (Named(actor)) return true;
    return IsCreature(actor) && coop::npc_mirror_brain::IsParkedClass(R::ClassOf(actor));
}

bool HasCopy(void* actor) {
    const NamedHitter* const h = g_devNameAll ? nullptr : Named(actor);
    return !h || h->hasCopy;
}

void DevNameAll(bool on) { g_devNameAll = on; }

}  // namespace coop::creature_hit
