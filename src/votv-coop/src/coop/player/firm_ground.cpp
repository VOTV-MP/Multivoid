// coop/player/firm_ground.cpp -- see coop/player/firm_ground.h.

#include "coop/player/firm_ground.h"

#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

namespace coop::firm_ground {
namespace {

namespace E = ue_wrap::engine;

// The body is let down from this far over the claimed feet: the floor's own roughness reaches so high (a slope, a step).
constexpr float kAboveFeetCm = 30.f;
// It is slimmer than a player and its head lower, for the host's copy of the world may stand a little otherwise than the
// guest's. A player's centre is never nearer a wall than its whole radius.
constexpr float kSlimRadius = 0.6f;
constexpr float kHeadCm = 5.f;

// The host's world as a body let down in it finds it: its context actor, and the bodies no floor or wall is made of. A
// remote player's body has parts beside its pawn capsule, so it is ignored whole.
struct World {
    void*   self = nullptr;
    float   radius = 0.f;  // a player's capsule
    void*   ignore[coop::players::kMaxPeers] = {};
    int32_t ignores = 0;
    ue_wrap::trace::Hit met;
};

Drop DropBody(void* ctx, const ue_wrap::FVector& centre, float halfCm, float downCm) {
    World& w = *static_cast<World*>(ctx);
    Drop d;
    d.asked = ue_wrap::trace::CapsuleDrop(w.self, centre, w.radius * kSlimRadius, halfCm, downCm,
                                          w.ignores ? w.ignore : nullptr, w.ignores, &w.met);
    d.inside = d.asked && w.met.blocked && w.met.startInside;
    d.landed = d.asked && w.met.blocked && !w.met.startInside;
    d.fellCm = w.met.distance;
    return d;
}

}  // namespace

const char* Why(Refusal r) {
    switch (r) {
        case Refusal::None: return "firm ground";
        case Refusal::Seated: return "the caller is seated";
        case Refusal::OtherMap: return "on another map";
        case Refusal::Untraced: return "the place could not be traced";
        case Refusal::InAir: return "in the air";
        case Refusal::Inside: return "inside something";
    }
    return "?";
}

int32_t PlayerBodies(void** out) {
    coop::players::Registry& reg = coop::players::Registry::Get();
    int32_t n = 0;
    for (int slot = 1; slot < static_cast<int>(coop::players::kMaxPeers); ++slot) {
        coop::RemotePlayer* p = reg.Puppet(static_cast<uint8_t>(slot));
        if (p && p->valid()) out[n++] = p->GetActor();
    }
    return n;
}

Refusal Judge(bool callerSeated, const ue_wrap::FVector& centre, float halfCm, float standHalfCm, DropFn drop, void* ctx,
              ue_wrap::FVector* stand, float* floorZ) {
    if (callerSeated) return Refusal::Seated;
    // The visited maps stand below this line and the host has none of them loaded: a player put there would drop out
    // of the world.
    if (centre.Z < coop::level_visit::kVisitFloorZ) return Refusal::OtherMap;
    if (!(halfCm > 0.f) || !(standHalfCm > 0.f)) return Refusal::Untraced;
    const float feetZ = centre.Z - halfCm;
    // The body reaches from kAboveFeetCm over the feet to kHeadCm under a standing head: whoever comes is put down
    // standing, so a claim crouched under a desk is inside something.
    const float bodyHalf = standHalfCm - (kAboveFeetCm + kHeadCm) * 0.5f;
    const Drop d = drop(ctx, {centre.X, centre.Y, feetZ + kAboveFeetCm + bodyHalf}, bodyHalf, kAboveFeetCm + kBelowCm);
    if (!d.asked) return Refusal::Untraced;
    if (d.inside) return Refusal::Inside;
    if (!d.landed) return Refusal::InAir;
    const float floor = feetZ + kAboveFeetCm - d.fellCm;
    if (floorZ) *floorZ = floor;
    *stand = {centre.X, centre.Y, floor + standHalfCm};
    return Refusal::None;
}

Refusal FirmGround(int callerSlot, bool callerSeated, const ue_wrap::FVector& centre, ue_wrap::FVector* stand,
                   float* floorZ, ue_wrap::trace::Hit* met) {
    UE_ASSERT_GAME_THREAD("firm_ground::FirmGround");
    coop::players::Registry& reg = coop::players::Registry::Get();
    World world;
    world.self = reg.Local();
    world.ignores = PlayerBodies(world.ignore);
    coop::RemotePlayer* caller = callerSlot > 0 && callerSlot < static_cast<int>(coop::players::kMaxPeers)
                                     ? reg.Puppet(static_cast<uint8_t>(callerSlot))
                                     : nullptr;
    // A puppet never crouches, so its capsule is the standing one. A crouched caller's claim is the centre of the
    // smaller capsule, and its feet are reckoned from that.
    void* const body = caller && caller->valid() ? caller->GetActor() : world.self;
    const float standHalf = E::GetActorCharacterHalfHeight(body);
    world.radius = E::GetActorCharacterRadius(body);
    const float half = caller && caller->Crouched() ? ue_wrap::puppet::ReadCharacterCrouchedHalfHeight(body)
                                                    : standHalf;
    const Refusal said = Judge(callerSeated, centre, half, standHalf, &DropBody, &world, stand, floorZ);
    if (met) *met = world.met;
    return said;
}

}  // namespace coop::firm_ground
