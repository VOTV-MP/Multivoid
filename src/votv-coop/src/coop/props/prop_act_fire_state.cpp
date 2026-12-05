// coop/props/prop_act_fire_state.cpp -- the fire aspect of prop_act (coop/props/prop_act_fire.h): a prop burns, whatever its class is.
//
// One byte, `burning`. The host's copy is the one writer: a flammable lit or put out on it tells the state engine (the POSTs in
// coop/props/prop_act_fire.cpp), and a joiner's snapshot is the gamemode's `allBurningObjects` (a prop's fire is in the list
// from its `ignite_s` until its `extinguish`; a stale entry is dropped by reading the component), with the torch, whose fire is its
// own `burning` and not a flame component (ue_wrap::prop::HasOwnFlame), found among the Prop elements. A prop's `fireSize`,
// `effectRate` and bounds are its class defaults, read once inside `ignite_s` to build the emitter, and nothing sets them on a prop,
// so nothing else crosses, and the fuel does not either: the copy's tick and spread are cancelled, so what it is lit with is inert.
// A client's copy takes the byte through the game's own verbs on the owner (its `ignite`, which creates the component and runs the
// class's own override, and its `extinguishFire`), inside the write latch, so the copy shows what the host's shows and runs nothing
// more. Game thread.

#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_fire.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"

#include "ue_wrap/actors/prop_fire.h"

#include <cstdint>
#include <vector>

namespace coop::prop_act_fire {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace PF = coop::prop_act_families;
namespace F  = ue_wrap::prop;

// The fuel a copy is lit with: the game's own ceiling. Inert on a copy whose tick and spread are cancelled, so it only has to be
// positive for the flame to be lit.
constexpr float kCopyFuel = 60.0f;

bool ReadFire(void* prop, uint8_t* buf, uint8_t& len) {
    buf[0] = F::PropBurning(prop) ? 1 : 0;
    len = 1;
    return true;
}

// CLIENT: the host's fire onto this copy. A copy already as the host's is left alone (a joiner's snapshot of a fire the copy was
// born with, or a state told again). False when the verb did not run, and the state is held for a retry.
bool WriteFire(void* prop, const uint8_t* buf, uint8_t len, bool /*join*/) {
    if (len != 1) return false;
    const bool want = buf[0] != 0;
    if (F::PropBurning(prop) == want) return true;
    const ApplyScope latch;
    return want ? F::CallIgnite(prop, kCopyFuel) : F::CallExtinguishFire(prop);
}

bool ValidFire(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] <= 1; }

// HOST: each burning prop element, to the state engine. The flame components' owners come from the gamemode's `allBurningObjects`; a
// class with a flame of its own (the torch) is in that list only for the frame its `ignite` lasts, so those come from the Prop
// elements, once, at the join.
struct Visit {
    void (*emit)(void* ctx, void* actor);
    void* ctx;
};

void VisitBurning(void* ctx, void* actor) {
    const Visit& v = *static_cast<const Visit*>(ctx);
    if (IsPropElement(actor) && !F::HasOwnFlame(actor) && F::PropBurning(actor)) v.emit(v.ctx, actor);
}

void SnapshotFire(void (*emit)(void* ctx, void* actor), void* ctx) {
    Visit v{emit, ctx};
    F::ForEachBurningObject(&VisitBurning, &v);
    std::vector<EL::Registry::ActorIdPair> props;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, props);
    for (const EL::Registry::ActorIdPair& p : props)
        if (p.actor && !p.mirror && F::HasOwnFlame(p.actor) && F::PropBurning(p.actor)) emit(ctx, p.actor);
}

const PF::Family kFireFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Fire),
    .name = "fire",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .stateKind = kFireKind,
    .read = &ReadFire,
    .write = &WriteFire,
    .valid = &ValidFire,
    .aspect = true,
    .snapshotVisit = &SnapshotFire,
};
const PF::Registrar kRegisterFire(kFireFamily);

}  // namespace
}  // namespace coop::prop_act_fire
