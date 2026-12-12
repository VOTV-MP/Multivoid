// coop/building/hit_target_building.cpp -- see coop/building/hit_target_building.h.

#include "coop/building/hit_target_building.h"

#include "coop/building/building_inert.h"
#include "coop/building/building_state.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/hit_intent.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/obj_keyed_cache.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::hit_target_building {
namespace {

namespace R   = ue_wrap::reflection;
namespace EL  = coop::element;
namespace BS  = coop::building_state;
namespace BSD = coop::dev::building_state_drill;
namespace sg  = ue_wrap::script_gate;
using ue_wrap::FVector;

uint32_t g_unbound = 0;
uint32_t g_declined = 0;
bool     g_declinedSaid = false;
// The copies whose unbound swing has been said: an unbound copy has no element id, so the object stands for it.
ue_wrap::ObjKeyedCache<bool, 8> g_unboundSaid;

// Whether the object's class is a health wall, held per class: every addDamage call on the client asks, and the class
// name is read once.
bool IsHealthWall(void* object) {
    static ue_wrap::ObjKeyedCache<bool, 32> sVerdicts;
    void* const cls = R::ClassOf(object);
    if (!cls) return false;
    if (const bool* held = sVerdicts.Find(cls)) return *held;
    return sVerdicts.Insert(cls, BS::IsHealthWallName(R::ClassNameOf(object)));
}

// The live health wall the element id names, else null.
void* WallOf(uint32_t eid) {
    void* actor = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Building);
    return actor && IsHealthWall(actor) ? actor : nullptr;
}

}  // namespace

uint32_t ClientClaim(const sg::Call& c, coop::hit_intent::Swing& swing) {
    if (!c.object || !coop::building_inert::ClientMustCancel() || !IsHealthWall(c.object)) return EL::kInvalidId;
    if (!coop::hit_intent::ReadLocalSwing(c, swing)) return EL::kInvalidId;

    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) {
        ++g_unbound;
        if (!g_unboundSaid.Find(c.object)) {
            g_unboundSaid.Insert(c.object, true);
            UE_LOGI("hit_target_building: a swing at a wall copy not yet bound to the host's is lost");
        }
        return coop::hit_intent::kClaimedUnsent;
    }
    if (EL::LiveActorOfType(eid, EL::ElementType::Building) != c.object) return EL::kInvalidId;

    // [dev] building_state_drill=hit_off: the claim is not made, so the swing falls to building_inert's cancel and nothing is
    // asked of the host.
    if (BSD::CurrentArm() == BSD::Arm::HitOff) {
        ++g_declined;
        if (!g_declinedSaid) {
            g_declinedSaid = true;
            UE_LOGW("hit_target_building: [dev] building_state_drill=hit_off -- a client's swing at a wall is not claimed");
        }
        return EL::kInvalidId;
    }
    BSD::ForgeHitPoint(swing.hitLoc);
    return static_cast<uint32_t>(eid);
}

void* HostTarget(uint32_t eid) { return WallOf(eid); }

bool HostApply(uint32_t eid, const coop::net::HitIntentPayload& judged) {
    void* const wall = WallOf(eid);
    if (!wall) return false;
    const FVector hitLoc{judged.hitLoc[0], judged.hitLoc[1], judged.hitLoc[2]};
    const FVector impact{judged.impact[0], judged.impact[1], judged.impact[2]};
    return ue_wrap::int_objects::InvokeAddDamage(wall, nullptr, judged.damage, hitLoc, impact);
}

void OnDisconnect() {
    g_unboundSaid.Clear();
    g_declinedSaid = false;
}

uint32_t UnboundCount() { return g_unbound; }

uint32_t DeclinedCount() { return g_declined; }

}  // namespace coop::hit_target_building
