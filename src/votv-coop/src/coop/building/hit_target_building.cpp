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
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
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
// [dev] The path of a client's addDamage through ClientClaim: every call that reached it, the ones on a health wall, and the
// wall's exits that said nothing.
uint32_t g_asked = 0;
uint32_t g_wallEntries = 0;
uint32_t g_notInert = 0;
uint32_t g_notLocalSwing = 0;
uint32_t g_notLiveActor = 0;
// The copies whose unbound swing has been said: an unbound copy has no element id, so the object stands for it.
ue_wrap::ObjKeyedCache<bool, 8> g_unboundSaid;

// The three health-wall classes, resolved once (ClassByName answers null for a class not yet listed): a slot still null is
// looked up again when the class set moves, and every slot is dropped when any class is unlisted.
void* const* WallClasses() {
    constexpr size_t kN = sizeof(BS::kHealthWallClasses) / sizeof(BS::kHealthWallClasses[0]);
    static void*    sCls[kN] = {};
    static uint64_t sSetVersion = ~0ull, sUnlistVersion = ~0ull;
    const uint64_t unlist = ue_wrap::object_index::ClassUnlistVersion();
    const uint64_t set = ue_wrap::object_index::ClassSetVersion();
    if (unlist != sUnlistVersion) {
        for (void*& c : sCls) c = nullptr;
        sUnlistVersion = unlist;
        sSetVersion = ~0ull;
    }
    if (set != sSetVersion) {
        sSetVersion = set;
        for (size_t i = 0; i < kN; ++i)
            if (!sCls[i]) sCls[i] = ue_wrap::object_index::ClassByName(BS::kHealthWallClasses[i]);
    }
    return sCls;
}

// Whether the object's class is one of the three: every addDamage call on the client asks, so it is pointer compares.
bool IsHealthWall(void* object) {
    void* const cls = R::ClassOf(object);
    if (!cls) return false;
    void* const* walls = WallClasses();
    return cls == walls[0] || cls == walls[1] || cls == walls[2];
}

// The live health wall the element id names, else null.
void* WallOf(uint32_t eid) {
    void* actor = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Building);
    return actor && IsHealthWall(actor) ? actor : nullptr;
}

}  // namespace

uint32_t ClientClaim(const sg::Call& c, coop::hit_intent::Swing& swing) {
    ++g_asked;
    if (!c.object || !IsHealthWall(c.object)) return EL::kInvalidId;
    ++g_wallEntries;
    if (!coop::building_inert::ClientMustCancel()) {
        ++g_notInert;
        return EL::kInvalidId;
    }
    if (!coop::hit_intent::ReadLocalSwing(c, swing)) {
        ++g_notLocalSwing;
        return EL::kInvalidId;
    }

    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    if (eid == EL::kInvalidId) {
        ++g_unbound;
        if (!g_unboundSaid.Find(c.object)) {
            g_unboundSaid.Insert(c.object, true);
            UE_LOGI("hit_target_building: a swing at a wall copy not yet bound to the host's is lost");
        }
        return coop::hit_intent::kClaimedUnsent;
    }
    if (EL::LiveActorOfType(eid, EL::ElementType::Building) != c.object) {
        ++g_notLiveActor;
        return EL::kInvalidId;
    }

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
    g_unbound = 0;
    g_declined = 0;
    g_asked = 0;
    g_wallEntries = 0;
    g_notInert = 0;
    g_notLocalSwing = 0;
    g_notLiveActor = 0;
}

uint32_t UnboundCount() { return g_unbound; }

uint32_t DeclinedCount() { return g_declined; }

uint32_t AskedCount() { return g_asked; }

uint32_t WallEntryCount() { return g_wallEntries; }

uint32_t NotInertCount() { return g_notInert; }

uint32_t NotLocalSwingCount() { return g_notLocalSwing; }

uint32_t NotLiveActorCount() { return g_notLiveActor; }

}  // namespace coop::hit_target_building
