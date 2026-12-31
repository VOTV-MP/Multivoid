// coop/creatures/creature_hit.cpp -- see coop/creatures/creature_hit.h.

#include "coop/creatures/creature_hit.h"

#include "coop/creatures/npc_mirror_brain.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/reflection.h"

namespace coop::creature_hit {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;

bool IsCreature(void* actor) {
    if (!actor) return false;
    const EL::Registry& reg = EL::Registry::Get();
    const EL::ElementId eid = reg.EidForActor(actor);
    if (eid == EL::kInvalidId) return false;
    const EL::Element* el = reg.Get(eid);
    return el && coop::npc_mirror_brain::CarriesFamily(*el);  // an Npc, or a family's own prop
}

bool IsDelivered(void* actor) {
    if (ue_wrap::ambient_creature::IsWalker(actor)) return true;  // a prop, not an Npc, and its copy's timers are off
    // The Thunder Wisp's zap, which its mirror on a client never makes (its tick is parked there).
    if (actor && R::ClassNameOf(actor) == L"hoelUfoAttack_C") return true;
    // The component of a thing the following Ariral threw, which it alone throws and only here: its trace punches whom the
    // thing crosses, with no creature to name.
    if (actor && R::ClassNameOf(actor) == L"propThrown_C") return true;
    return IsCreature(actor) && coop::npc_mirror_brain::IsParkedClass(R::ClassOf(actor));
}

}  // namespace coop::creature_hit
