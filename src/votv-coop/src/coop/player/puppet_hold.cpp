// coop/player/puppet_hold.cpp -- see coop/player/puppet_hold.h.

#include "coop/player/puppet_hold.h"

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"      // GetActorRootMass / SetActorRootPhysicsVelocity
#include "ue_wrap/engine/engine_component.h"   // SetComponentTickEnabled (the handle's own tick)
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerGrabHandle / SetPhysicsHandleTarget

#include <cmath>

namespace coop::puppet_hold {
namespace {

namespace E = ue_wrap::engine;

// grabLen reads frozen at 150 on the puppet -- the BP-authored hold distance. We use it directly,
// because the puppet's grabLen Timeline never advances and there is no live value to read. (The
// remote player's scroll-wheel change of its own grabLen, 50..150, is not on the wire.)
constexpr float kGrabLenCm = 150.f;

InView FromRotator(const ue_wrap::FRotator& r) {
    InView q;
    E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, q.x, q.y, q.z, q.w);
    return q;
}

// a * b: the rotation b, then the rotation a.
InView Mul(const InView& a, const InView& b) {
    return InView{ a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                   a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                   a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                   a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}

}  // namespace

InView TurnInView(uint8_t slot, const ue_wrap::FRotator& rot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    if (!rp || !rp->valid()) return InView{};
    InView view = FromRotator(rp->GetSyncedAimRotation());
    view.x = -view.x; view.y = -view.y; view.z = -view.z;   // the inverse of a unit quaternion
    return Mul(view, FromRotator(rot));
}

bool StartHandle(uint8_t slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    void* const phc = (rp && rp->valid()) ? E::ReadMainPlayerGrabHandle(rp->GetActor()) : nullptr;
    return phc && E::SetComponentTickEnabled(phc, true);
}

// The hold point is where the remote player looks, with the grab's orientation carried round by the view; it goes to the
// puppet's OWN physics handle as its target, the call the player's tick makes natively (mainPlayer:
// grabHandle->SetTargetLocationAndRotation(Camera + forward * grabLen, grabrot)). Writing the body's location instead made
// it a kinematic collider, which shoves any dynamic body with no force limit.
// The camera and not the nameplate anchor, which floats above the skull and low-passes its height: measured 19 cm higher
// than the camera the game holds from.
bool Steer(coop::RemotePlayer& rp, const InView& turn, ue_wrap::FVector& hold) {
    ue_wrap::FVector eye;
    if (!rp.TryGetEyePosition(eye)) return false;
    const ue_wrap::FVector fwd = rp.GetSyncedAimDirection();
    hold = ue_wrap::FVector{ eye.X + fwd.X * kGrabLenCm, eye.Y + fwd.Y * kGrabLenCm, eye.Z + fwd.Z * kGrabLenCm };
    const InView q = Mul(FromRotator(rp.GetSyncedAimRotation()), turn);
    E::SetPhysicsHandleTarget(E::ReadMainPlayerGrabHandle(rp.GetActor()), hold, E::QuatToRotator(q.x, q.y, q.z, q.w));
    return true;
}

// The launch is the engine's projectile-toss suggestion, which reduces to this, with no cap, a deliberate throw. The host
// holds the real body, so it reads the true mass; the puppet's velocity stands in for the thrower's locomotion.
ue_wrap::FVector Throw(coop::RemotePlayer& rp, void* body, const ue_wrap::FVector& camFwd) {
    ue_wrap::FVector dir = camFwd;
    const float len = std::sqrt(dir.X * dir.X + dir.Y * dir.Y + dir.Z * dir.Z);
    if (std::isfinite(len) && len > 1.0e-3f) dir = ue_wrap::FVector{dir.X / len, dir.Y / len, dir.Z / len};
    else dir = rp.GetSyncedAimDirection();
    const float mass  = E::GetActorRootMass(body);
    const float speed = 15000.f / ((mass > 10.f) ? mass : 10.f);   // FMax(objMass, 10): an unread mass floors to 10
    const ue_wrap::FVector pv = E::GetActorVelocity(rp.GetActor());
    const ue_wrap::FVector lin{ dir.X * speed + pv.X, dir.Y * speed + pv.Y, dir.Z * speed + pv.Z };
    E::SetActorRootPhysicsVelocity(body, lin, ue_wrap::FVector{0.f, 0.f, 0.f});
    return lin;
}

}  // namespace coop::puppet_hold
