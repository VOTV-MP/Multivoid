// coop/dev/erie_drill_world.cpp -- what the Erie drill's arms read of the world and lay into it: the counts of the Erie
// family, the mirror an element id names, the two roles' start gates, the layings and the host's own feed. See
// coop/dev/erie_drill.h. Game thread.

#include "erie_drill_detail.h"

#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"  // PropFamily
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

namespace coop::dev::erie_drill::detail {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;

namespace {

// An actor of `cls` spawned ahead of the local player.
void* LayAhead(void* cls) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!cls || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    at.X += kAheadCm;
    return E::SpawnActor(cls, at);
}

}  // namespace

Counted CountOf(const wchar_t* const* classes, size_t n) {
    Counted c;
    for (size_t k = 0; k < n; ++k) {
        void* found[64];
        const int got = ue_wrap::world_instances::Find(classes[k], found, 64);
        for (int i = 0; i < got; ++i) {
            ++c.all;
            const EL::ElementId e = EL::Registry::Get().EidForActor(found[i]);
            if (e == EL::kInvalidId) {
                ++c.unnamed;
                continue;
            }
            c.eid = static_cast<uint32_t>(e);
        }
    }
    return c;
}

Counted CountLiving() { return CountOf(kLiving, sizeof(kLiving) / sizeof(kLiving[0])); }
Counted CountDrags() { return CountOf(kDrags, sizeof(kDrags) / sizeof(kDrags[0])); }

int CountClass(const wchar_t* cls) {
    void* found[64];
    return ue_wrap::world_instances::Find(cls, found, 64);
}

void* MirrorOf(uint32_t eid) {
    return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor);
}

bool HostMayStart(coop::net::Session& s) {
    return coop::host_world_settle::Settled() && s.IsSlotWorldReady(kSlot) &&
           coop::prop_snapshot::IsBracketClosed(kSlot) && !coop::join_window_baseline::IsLateWindowOpen(kSlot);
}

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* PropClass(const wchar_t* cls) {
    namespace CR = ue_wrap::class_resolve;
    return CR::ResolveClass(cls, ue_wrap::prop::PropFamily(), CR::Load::Immediate).cls;
}

void* LayProp(const wchar_t* cls) { return LayAhead(PropClass(cls)); }

// A drag's own tick turns it into a live Erie on the ground or wall it meets (erieDrag_C ReceiveTick); stopped, it stays
// the drag the arms lay.
void* LayDrag() {
    void* const drag = LayAhead(ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/misc/erieDrag.erieDrag_C"));
    return drag && E::SetActorTickEnabled(drag, false) ? drag : nullptr;
}

const char* HostFeeds(void* erie, bool& eaten) {
    eaten = false;
    if (!coop::dev::drill_hand::TakeIntoHandNow(L"cheese", L"prop_food_cheese_C"))
        return "a cheese did not come into the host's hand";
    void* const cheese = coop::hand_carry::LocalHeld();
    if (!cheese) return "the host's hand reads empty after the take";
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(erie), L"playerUsedOn"));
    if (!pf.valid()) return "the Erie has no playerUsedOn";
    pf.Set<void*>(L"player", coop::players::Registry::Get().Local());
    pf.Set<void*>(L"holdObject", cheese);
    if (!ue_wrap::Call(erie, pf)) return "the Erie's playerUsedOn did not run";
    eaten = !R::IsLive(cheese);
    return nullptr;
}

}  // namespace coop::dev::erie_drill::detail
