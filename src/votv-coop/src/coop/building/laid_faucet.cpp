// coop/building/laid_faucet.cpp -- see coop/building/laid_faucet.h.

#include "coop/building/laid_faucet.h"

#include "coop/net/session.h"  // kMaxPeers
#include "coop/player/players_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace coop::laid_faucet {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace TR = ue_wrap::trace;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kLookRadiusUU = 2.f;     // the player's look is a sphere of this radius, and the game puts at its middle
constexpr float kWaterDownUU = 200.f;    // the item's own line down to water
constexpr uint8_t kWaterObjects[] = {9}; // the object type that line looks for
constexpr float kYawFromPlayer = 90.f;   // the faucet stands turned this far from its player
constexpr float kGroundRadiusUU = 5.f;   // the ground is met by this sphere, from above the place to below it
constexpr float kGroundUpUU = 10.f;
constexpr float kGroundDownUU = 20.f;

}  // namespace

Ground GroundAt(void* item, const FVector& at, void* physMaterial) {
    ue_wrap::ParamFrame f(item ? R::FindDispatchFunctionCached(R::ClassOf(item), L"Filter") : nullptr);
    TR::Hit water{};
    if (!f.valid() || !f.Set<void*>(L"ItemToFind", physMaterial) || !ue_wrap::Call(item, f) ||
        !TR::LineHitForObjects(item, at, {at.X, at.Y, at.Z - kWaterDownUU}, kWaterObjects, 1, nullptr, 0, &water))
        return Ground::Unread;
    return f.Get<bool>(L"ReturnValue") && water.blocked ? Ground::Takes : Ground::Refuses;
}

bool PlaceOf(void* player, const ue_wrap::hit_result::Hit& hit, float (&place)[6]) {
    FRotator body{};
    if (!player || !hit.blocking || !E::TryGetActorRotation(player, body)) return false;
    const float at[6] = {hit.location.X + hit.normal.X * kLookRadiusUU, hit.location.Y + hit.normal.Y * kLookRadiusUU,
                         hit.location.Z + hit.normal.Z * kLookRadiusUU, 0.f, body.Yaw + kYawFromPlayer, 0.f};
    std::memcpy(place, at, sizeof(at));
    return true;
}

bool Stands(void* item, const FVector& at) {
    void* bodies[coop::net::kMaxPeers] = {};
    const int n = coop::players::Registry::Get().LiveBodies(bodies, static_cast<int>(coop::net::kMaxPeers));
    TR::Hit hit{};
    return TR::SphereHitChannel(item, {at.X, at.Y, at.Z + kGroundUpUU}, {at.X, at.Y, at.Z - kGroundDownUU}, kGroundRadiusUU, 0,
                                bodies, n, &hit) &&
           hit.blocked && GroundAt(item, at, hit.physMaterial) == Ground::Takes;
}

void* Put(void* item, const FVector& at, const FRotator& rot) {
    void* const cls = ue_wrap::object_index::ClassByName(kPieceClass);
    void* const faucet = cls ? E::BeginDeferredSpawn(cls, at, rot, 1) : nullptr;
    if (!faucet) {
        UE_LOGE("laid_faucet: HOST the faucet %s -- not put, the item stays", cls ? "did not spawn" : "has no class here");
        return nullptr;
    }
    if (!E::FinishDeferredSpawn(faucet, at, rot)) {
        UE_LOGE("laid_faucet: HOST the faucet did not finish its spawn -- destroyed, the item stays");
        E::DestroyActor(faucet);
        return nullptr;
    }
    E::DestroyActor(item);
    return faucet;
}

void ShowWater(void* actor) {
    if (!ue_wrap::component_calls::CallParamlessNamed(actor, L"upd"))
        UE_LOGW("laid_faucet: `upd` did not run on a faucet's copy -- its water may not show");
}

}  // namespace coop::laid_faucet
