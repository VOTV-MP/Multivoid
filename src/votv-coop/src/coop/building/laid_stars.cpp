// coop/building/laid_stars.cpp -- see coop/building/laid_stars.h.

#include "coop/building/laid_stars.h"

#include "coop/net/session.h"  // kMaxPeers
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"  // IsActorRootSimulatingPhysics

#include <cmath>

namespace coop::laid_stars {
namespace {

namespace E  = ue_wrap::engine;
namespace TR = ue_wrap::trace;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kLookRadiusUU = 2.f;  // the player's look is a sphere of this radius, and the game sticks at its middle
constexpr float kOutUU = 1.f;         // the surface is met from here outside the place to here inside it
constexpr float kInUU = 5.f;
constexpr float kRadToDeg = 57.29578f;

bool Loose(void* actor) { return actor && E::IsActorRootSimulatingPhysics(actor); }

}  // namespace

bool PlaceOf(const ue_wrap::hit_result::Hit& hit, FVector& at, FRotator& rot) {
    if (!hit.blocking || Loose(hit.actor)) return false;
    at = hit.location;
    const FVector& n = hit.normal;
    rot = {std::atan2(n.Z, std::sqrt(n.X * n.X + n.Y * n.Y)) * kRadToDeg, std::atan2(n.Y, n.X) * kRadToDeg, 0.f};
    return true;
}

bool Surface(const FVector& at, const FRotator& rot) {
    void* bodies[coop::net::kMaxPeers] = {};
    const int n = coop::players::Registry::Get().LiveBodies(bodies, static_cast<int>(coop::net::kMaxPeers));
    const float p = rot.Pitch / kRadToDeg, y = rot.Yaw / kRadToDeg;
    const FVector out{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    TR::Hit hit{};
    return TR::SphereHitChannel(coop::players::Registry::Get().Local(),
                                {at.X + out.X * kOutUU, at.Y + out.Y * kOutUU, at.Z + out.Z * kOutUU},
                                {at.X - out.X * kInUU, at.Y - out.Y * kInUU, at.Z - out.Z * kInUU}, kLookRadiusUU, 0, bodies, n,
                                &hit) &&
           hit.blocked && !Loose(hit.actor);
}

bool Stick(const FVector& at, const FRotator& rot) {
    void* const cls = ue_wrap::object_index::ClassByName(kPieceClass);
    void* const stars = cls ? E::BeginDeferredSpawn(cls, at, rot, 1) : nullptr;
    if (!stars) {
        UE_LOGE("laid_stars: HOST the stars %s -- none stuck", cls ? "did not spawn" : "have no class here");
        return false;
    }
    if (E::FinishDeferredSpawn(stars, at, rot)) return true;
    E::DestroyActor(stars);
    return false;
}

}  // namespace coop::laid_stars
