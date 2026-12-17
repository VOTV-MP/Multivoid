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
uint32_t g_declinedNail = 0;
bool     g_declinedSaid = false;
// [dev] The path of a client's addDamage through ClientClaim: every call that reached it, the ones on a piece (a health wall or
// a nail), and the piece's exits that said nothing.
uint32_t g_asked = 0;
uint32_t g_pieceEntries = 0;
uint32_t g_notInert = 0;
uint32_t g_notLocalSwing = 0;
uint32_t g_notLiveActor = 0;
// The copies whose unbound swing has been said: an unbound copy has no element id, so the object stands for it.
ue_wrap::ObjKeyedCache<bool, 8> g_unboundSaid;

constexpr size_t kWallSlots = sizeof(BS::kHealthWallClasses) / sizeof(BS::kHealthWallClasses[0]);
constexpr size_t kNailSlots = sizeof(BS::kNailClasses) / sizeof(BS::kNailClasses[0]);
constexpr size_t kPieceSlots = kWallSlots + kNailSlots;

const wchar_t* PieceClassName(size_t slot) {
    return slot < kWallSlots ? BS::kHealthWallClasses[slot] : BS::kNailClasses[slot - kWallSlots];
}

// The ten hit-piece classes (the three health walls, then the seven nails), resolved once (ClassByName answers null for a class
// not yet listed): a slot still null is looked up again when the class set moves, and every slot is dropped when any class is
// unlisted.
void* const* PieceClasses() {
    static void*    sCls[kPieceSlots] = {};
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
        for (size_t i = 0; i < kPieceSlots; ++i)
            if (!sCls[i]) sCls[i] = ue_wrap::object_index::ClassByName(PieceClassName(i));
    }
    return sCls;
}

// The slot of the object's class among the ten (a wall's below kWallSlots, a nail's from it), else -1: every addDamage call on
// the client asks, so it is pointer compares.
int PieceSlot(void* object) {
    void* const cls = R::ClassOf(object);
    if (!cls) return -1;
    void* const* classes = PieceClasses();
    for (size_t i = 0; i < kPieceSlots; ++i)
        if (cls == classes[i]) return static_cast<int>(i);
    return -1;
}

bool IsHitPiece(void* object) { return PieceSlot(object) >= 0; }

// The live hit piece (a health wall or a nail) the element id names, else null.
void* PieceOf(uint32_t eid) {
    void* actor = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Building);
    return actor && IsHitPiece(actor) ? actor : nullptr;
}

}  // namespace

uint32_t ClientClaim(const sg::Call& c, coop::hit_intent::Swing& swing) {
    ++g_asked;
    if (!c.object) return EL::kInvalidId;
    const int slot = PieceSlot(c.object);
    if (slot < 0) return EL::kInvalidId;
    ++g_pieceEntries;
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
            UE_LOGI("hit_target_building: a swing at a piece copy not yet bound to the host's is lost");
        }
        return coop::hit_intent::kClaimedUnsent;
    }
    if (EL::LiveActorOfType(eid, EL::ElementType::Building) != c.object) {
        ++g_notLiveActor;
        return EL::kInvalidId;
    }

    // [dev] building_state_drill=hit_off and nail_hit_off: the claim is not made, so the swing falls to building_inert's cancel
    // and nothing is asked of the host. A nail's decline is counted apart from a wall's.
    if (BSD::CurrentArm() == BSD::Arm::HitOff || BSD::CurrentArm() == BSD::Arm::NailHitOff) {
        if (static_cast<size_t>(slot) >= kWallSlots) ++g_declinedNail;
        else ++g_declined;
        if (!g_declinedSaid) {
            g_declinedSaid = true;
            UE_LOGW("hit_target_building: [dev] building_state_drill=hit_off or nail_hit_off -- a client's swing at a piece is not "
                    "claimed");
        }
        return EL::kInvalidId;
    }
    BSD::ForgeHitPoint(swing.hitLoc);
    return static_cast<uint32_t>(eid);
}

void* HostTarget(uint32_t eid) { return PieceOf(eid); }

bool HostApply(uint32_t eid, const coop::net::HitIntentPayload& judged) {
    void* const piece = PieceOf(eid);
    if (!piece) return false;
    const FVector hitLoc{judged.hitLoc[0], judged.hitLoc[1], judged.hitLoc[2]};
    const FVector impact{judged.impact[0], judged.impact[1], judged.impact[2]};
    return ue_wrap::int_objects::InvokeAddDamage(piece, nullptr, judged.damage, hitLoc, impact);
}

void OnDisconnect() {
    g_unboundSaid.Clear();
    g_declinedSaid = false;
    g_unbound = 0;
    g_declined = 0;
    g_declinedNail = 0;
    g_asked = 0;
    g_pieceEntries = 0;
    g_notInert = 0;
    g_notLocalSwing = 0;
    g_notLiveActor = 0;
}

uint32_t UnboundCount() { return g_unbound; }

uint32_t DeclinedCount() { return g_declined; }

uint32_t DeclinedNailCount() { return g_declinedNail; }

uint32_t AskedCount() { return g_asked; }

uint32_t PieceEntryCount() { return g_pieceEntries; }

uint32_t NotInertCount() { return g_notInert; }

uint32_t NotLocalSwingCount() { return g_notLocalSwing; }

uint32_t NotLiveActorCount() { return g_notLiveActor; }

}  // namespace coop::hit_target_building
