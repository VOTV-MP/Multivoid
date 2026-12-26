// coop/dev/end_drill_cast.cpp -- see coop/dev/end_drill_detail.h: the things the drill's legs make and read.

#include "end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp (a prop_C named by a row)

#include "coop/dev/spawn_npc.h"
#include "coop/element/element.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/trash_channel.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

namespace coop::dev::end_drill::detail {
namespace {

namespace CD = coop::dev::coffee_drill::detail;
namespace E  = ue_wrap::engine;
namespace PT = coop::prop_element_tracker;
namespace R  = ue_wrap::reflection;

constexpr float kFallingCmS = -100.f;   // a clump moving down faster than this is falling
constexpr size_t kClumpCap = 1024;

struct Out {
    void** out;
    size_t cap, n;
};

void Collect(void* ctx, void* obj, int32_t /*index*/) {
    Out& o = *static_cast<Out*>(ctx);
    if (o.n < o.cap && R::IsLive(obj) && R::ToString(R::NameOf(obj)).rfind(L"Default__", 0) != 0) o.out[o.n++] = obj;
}

}  // namespace

void* Me() {
    void* const p = coop::players::Registry::Get().Local();
    return (p && R::IsLive(p) && E::GetController(p)) ? p : nullptr;
}

ue_wrap::FVector Beside(void* me, float fwd, float right, float up) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(me, at);
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    return ue_wrap::FVector{at.X + f.X * fwd - f.Y * right, at.Y + f.Y * fwd + f.X * right, at.Z + up};
}

void* SpawnCreature(void* me) {
    // A kerfur: it needs no player and no time of day.
    return coop::dev::spawn_npc::SpawnAt(ue_wrap::profile::name::NpcClass_KerfurOmega, Beside(me, 400.f, 200.f, 0.f));
}

void* SpawnEye(void* me) {
    return coop::dev::spawn_npc::SpawnAt(ue_wrap::profile::name::NpcClass_Eyer, Beside(me, -1500.f, 0.f, 0.f));
}

void* SpawnCup(const ue_wrap::FVector& at) { return CD::SpawnProp(L"prop_C", at, L"cup"); }

void* SpawnRain() {
    // The game's own spawn of the event, as the clump probe's knob makes it: the origin, no rotation, the class's own
    // collision handling; the event then rains clumps about the camera.
    void* cls = ue_wrap::object_index::ClassByName(L"event_fleshRain_C");
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/event_fleshRain.event_fleshRain_C");
    if (!cls) return nullptr;
    const ue_wrap::FVector origin;
    const ue_wrap::FRotator none;
    void* const actor = E::BeginDeferredSpawn(cls, origin, none, /*collision=*/0);
    return (actor && E::FinishDeferredSpawn(actor, origin, none)) ? actor : nullptr;
}

bool Falling(void* clump) { return clump && R::IsLive(clump) && E::GetActorVelocity(clump).Z < kFallingCmS; }

size_t Clumps(void** out, size_t cap) {
    void* const base = ue_wrap::prop::GarbageClumpClass();
    Out o{out, cap, 0};
    if (base) ue_wrap::object_index::ForEachInstanceOfKind(base, &Collect, &o);
    return o.n;
}

void* PickClump(bool carried, uint32_t& eid) {
    static void* found[kClumpCap];
    const size_t n = Clumps(found, kClumpCap);
    for (size_t i = 0; i < n; ++i) {
        void* const clump = found[i];
        const coop::element::ElementId id = PT::GetPropElementIdForActor(clump);
        if (carried && (id == coop::element::kInvalidId || !coop::trash_channel::IsCarrying(id) ||
                        coop::trash_channel::HasPendingSettle(id) || coop::trash_channel::LiveActorOf(id) != clump))
            continue;
        if (!Falling(clump)) continue;
        eid = id == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(id);
        return clump;
    }
    return nullptr;
}

}  // namespace coop::dev::end_drill::detail
