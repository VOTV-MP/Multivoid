// coop/dev/erie_drill_lift.cpp -- the Erie drill's arms of a guest that carries the living Erie: pickup, pickup-throw,
// pickup-fall and pickup-leave. See coop/dev/erie_drill.h.
//
// The host lays an Erie hold on open ground and names the Erie. The client walks to its mirror by the director and calls the copy's own
// pick-up, the call the use menu makes. Once the host's word says it carries a drag, the client turns its view a quarter
// round and levels it, and once its view and the drag it sees are at rest the drag must hang where it looks. It then lets go
// by the use key's own press, throws by the fire key's, or falls by the game's own ragdoll verb; in pickup-leave it leaves
// as soon as it carries. The Erie the drag lands as is measured against where the client stood and looked, and the host
// judges its own world last: one Erie, no drag, and the hold ended the arm's way. The fall the host judges as it sees it: a
// puppet that lies and a hold that still stands after the host's next tick. A leave's end it reads from the carry's
// record of holds a leave ended, which outlasts the session's end.

#include "erie_drill_detail.h"

#include "coop/creatures/erie_carry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/drill_peer.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_erie.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"   // RootComponentOf
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <memory>

namespace coop::dev::erie_drill::detail {

namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace EC = coop::erie_carry;
namespace PE = coop::prop_act_erie;
namespace R  = ue_wrap::reflection;

namespace {

constexpr float kWalkReachCm = 150.f;
constexpr float kActDistCm = 250.f;
constexpr int kWalkDeadlineS = 120;
constexpr int kWalks = 5;               // the Erie wanders
constexpr uint8_t kActionPickUp = 7;
constexpr float kHoldCm = 150.f;        // the game's hold distance from the camera
constexpr float kSwingCm = 25.f;      // the drag's own ball of 11 cm, and how far it swings past the hold
constexpr float kClearCm = 600.f;     // how far ahead the room is looked at
constexpr int kTurnSteps = 9;         // the looks over a quarter round
constexpr float kFollowCm = 60.f;       // how far off the point it looks at the drag may hang once both are at rest
constexpr uint64_t kRestMs = 1500;      // a view and a drag that have not moved for this long are at rest
constexpr float kRestCm = 3.f;
constexpr float kRestDeg = 1.f;
constexpr float kNearCm = 150.f;        // an Erie let go lands no farther from under the hold point than this, and a thrown
                                        // one farther
constexpr float kAheadDeg = 45.f;       // how far off the guest's view a thrown Erie may land
constexpr float kRadPerDeg = 3.14159265f / 180.f;
constexpr int kTraceTicks = 60;
constexpr int kTake = static_cast<int>(PE::Op::Take);

bool Throws() { return CurrentArm() == Arm::PickupThrow; }
bool Falls() { return CurrentArm() == Arm::PickupFall; }
bool Leaves() { return CurrentArm() == Arm::PickupLeave; }

enum class HS { Start, WaitNamed, WaitActed, Judge };
HS g_h = HS::Start;
Wait g_hostWait;
bool g_lay = false;          // the guest's puppet lay with its hold standing at the last tick
uint32_t g_heldDrag = 0;     // pickup-leave: the drag the guest held at the last tick it was in
uint32_t g_leaveBase = 0;    // pickup-leave: the holds a leave had ended by that tick
bool g_gone = false;         // pickup-leave: the guest was out at the last tick
int g_traced = 0;            // the ticks of the hold said so far

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

// The guest's act is over: the hold ended the arm's way, once, and one Erie stands in the host's world. pickup-leave has no
// counts, which the last guest's leave resets: its hold's end was judged as the guest went.
void JudgeHost() {
    const EC::dev::Counts& c = EC::dev::Read();
    const uint32_t wanted = Falls() ? c.holderGone : Throws() ? c.thrown : c.dropped;
    if (!Leaves() && (c.taken != 1 || wanted != 1))
        return Fail("the hold did not end the arm's way once (taken %u, let go %u, thrown %u, the holder gone %u, the drag gone %u)",
                    c.taken, c.dropped, c.thrown, c.holderGone, c.gone);
    const int living = CountLiving().all, drags = CountDrags().all;
    if (living > 1) return Fail("%d living Eries stand after one was carried", living);
    if (living != 1 || drags) {   // still in the air, or not in the object index yet
        g_hostWait.Late("the carried Erie never stood again in the host's world");
        return;
    }
    Pass(Falls()    ? "the guest fell and the Erie it carried left its hand and landed"
         : Leaves() ? "the guest left with the Erie in its hand: the host's drag fell and one Erie stands"
         : Throws() ? "the guest carried the host's Erie by its view and threw it: it landed ahead of it as one Erie"
                    : "the guest carried the host's Erie by its view and let it go: one Erie stands where it fell");
}

// The hold's first ticks, as the host has them: the drag, the point the puppet looks at, and whether its handle has the
// drag's body.
void TraceHold() {
    if (g_traced >= kTraceTicks) return;
    void* const drag = MirrorOf(EC::dev::HeldEid(static_cast<uint8_t>(kSlot)), kDragType);
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(kSlot));
    ue_wrap::FVector at{}, eye{};
    if (!drag || !rp || !rp->valid() || !E::TryGetActorLocation(drag, at) || !rp->TryGetEyePosition(eye)) return;
    ++g_traced;
    const ue_wrap::FVector look = rp->GetSyncedAimDirection(), v = E::GetActorVelocity(drag);
    void* const gripped = E::ReadPhysicsHandleGrabbedComponent(E::ReadMainPlayerGrabHandle(rp->GetActor()));
    Fact("hold tick %d at %llu: the drag (%.0f, %.0f, %.0f), velocity (%.0f, %.0f, %.0f), the handle has its body %d",
         g_traced, static_cast<unsigned long long>(::GetTickCount64()), at.X, at.Y, at.Z, v.X, v.Y, v.Z,
         gripped == E::RootComponentOf(drag) ? 1 : 0);
    Fact("hold tick %d: the eye (%.0f, %.0f, %.0f) looks (%.2f, %.2f, %.2f)", g_traced, eye.X, eye.Y, eye.Z, look.X, look.Y,
         look.Z);
}

// The carry as the host sees it: what ends the wait for the guest's act, or fails it at once.
void WatchCarry(coop::net::Session& s) {
    TraceHold();
    // A leave's session end resets the counts, so its arm reads them only while the guest is in.
    if ((!Leaves() || s.connected()) && PE::dev::Read().ran[kTake] && !EC::dev::Read().taken)
        return Fail("the host ran the pick-up and no hold began: the grip did not take, or the guest could not be told");
    if (Leaves()) {
        if (s.connected()) {
            g_heldDrag = EC::dev::HeldEid(static_cast<uint8_t>(kSlot));
            g_leaveBase = EC::dev::ReadLeaveEnds().count;
            g_gone = false;
            g_hostWait.Late("the guest never left", kBoundMs * 4);
            return;
        }
        if (!g_gone) {   // the pump's teardown of the guest has run by the next tick
            g_gone = true;
            return;
        }
        if (!g_heldDrag) return Invalid("the guest left with no hold standing");
        const EC::dev::LeaveEnds& ends = EC::dev::ReadLeaveEnds();
        if (ends.count != g_leaveBase + 1 || ends.eid != g_heldDrag)
            return Fail("the guest left and its leave ended no hold of the drag");
        return HostGo(HS::Judge);
    }
    if (Falls()) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(kSlot));
        const bool lies = rp && rp->valid() && rp->IsRagdollDisplayed() && EC::Carries(static_cast<uint8_t>(kSlot));
        if (lies && g_lay) return Fail("the guest's puppet lies and its hold still stands after the host's next tick");
        g_lay = lies;
    }
    if (!Heard(kActed)) {
        g_hostWait.Late("the client never ended its carry", kBoundMs * 4);
        return;
    }
    HostGo(HS::Judge);
}

enum class CSt { WaitReady, WaitWord, WaitMirror, Walk, WaitCarry, Hold, WaitLanded, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
std::shared_ptr<DR::BackgroundWalk> g_walk;
uint32_t g_eid = 0, g_drag = 0;
int g_walks = 0;
uint32_t g_repliesBase = 0;
ue_wrap::FVector g_from{};   // the point the client held the drag at as it let go
ue_wrap::FVector g_eye{};    // its camera's place and yaw as it let go
float g_yaw = 0.f;
struct Rest {                // the drag and the view as they last moved
    ue_wrap::FVector at{};
    ue_wrap::FRotator view{};
    uint64_t since = 0;
};
Rest g_rest;
DR::InputStub g_usePress{L"InpActEvt_use_K2Node_InputActionEvent_41"};
DR::InputStub g_firePress{L"InpActEvt_fire_K2Node_InputActionEvent_58"};

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

void StartWalk(void* copy) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(copy, at)) return Invalid("the mirror's place did not read");
    if (++g_walks > kWalks) return Invalid("the Erie moved off after every walk to it");
    g_walk = DR::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS, false, copy);
    if (!g_walk) return Invalid("the walk to the Erie did not start");
    ClientGo(CSt::Walk);
}

// The point this player's view holds a thing at.
ue_wrap::FVector HoldPoint() {
    const ue_wrap::FVector eye = E::GetCameraLocation();
    const ue_wrap::FRotator rot = E::GetCameraRotation();
    const float cp = std::cos(rot.Pitch * kRadPerDeg);
    return {eye.X + cp * std::cos(rot.Yaw * kRadPerDeg) * kHoldCm, eye.Y + cp * std::sin(rot.Yaw * kRadPerDeg) * kHoldCm,
            eye.Z + std::sin(rot.Pitch * kRadPerDeg) * kHoldCm};
}

// Whether the view and the drag, here at `at`, have both stood still for kRestMs.
bool AtRest(const ue_wrap::FVector& at) {
    const ue_wrap::FRotator view = E::GetCameraRotation();
    const uint64_t now = ::GetTickCount64();
    if (!g_rest.since || std::hypot(at.X - g_rest.at.X, at.Y - g_rest.at.Y, at.Z - g_rest.at.Z) > kRestCm ||
        YawOff(view.Yaw, g_rest.view.Yaw) > kRestDeg || std::fabs(view.Pitch - g_rest.view.Pitch) > kRestDeg)
        g_rest = Rest{at, view, now};
    return now - g_rest.since >= kRestMs;
}

// The use menu's own call on the mirror.
void PickUp(void* copy, void* me) {
    const uint32_t asked = PE::dev::Read().asked[kTake];
    g_repliesBase = PE::dev::Read().replies[kTake];
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(copy), L"actionOptionIndex"));
    if (!f.valid() || !f.Set<void*>(L"player", me) || !f.Set<uint8_t>(L"action", kActionPickUp) || !ue_wrap::Call(copy, f))
        return Invalid("the pick-up on the mirror did not dispatch");
    if (MirrorOf(g_eid, kErieType) != copy) return Fail("this client's own pick-up ran on its mirror: the copy ended here");
    if (PE::dev::Read().asked[kTake] != asked + 1) return Fail("the pick-up of the mirrored Erie asked nothing of the host");
    Fact("the pick-up is asked of the host, and the mirror stands");
    ClientGo(CSt::WaitCarry);
}

// How far ahead of this player's eye at `yaw` no static thing stands, up to kClearCm; -1 when it could not be traced.
float ClearAhead(void* me, const ue_wrap::FVector& eye, float yaw) {
    static constexpr uint8_t kStatic[] = {0};   // WorldStatic: what the drag's own tick traces against
    const float y = yaw * kRadPerDeg;
    const ue_wrap::FVector to{eye.X + std::cos(y) * kClearCm, eye.Y + std::sin(y) * kClearCm, eye.Z};
    ue_wrap::trace::Hit hit{};
    if (!ue_wrap::trace::SphereHitForObjects(me, eye, to, kSwingCm, kStatic, 1, nullptr, 0, &hit)) return -1.f;
    return hit.blocked ? hit.distance : kClearCm;
}

// A carried drag that meets a wall is an Erie again, as in the game. So the view turns to the side whose whole quarter is
// free as far as the drag hangs, and of two free sides to the one with more room ahead, which a throw needs.
void Turn(void* me) {
    void* const pc = E::GetController(me);
    if (!pc) return Invalid("the guest has no controller to turn");
    const ue_wrap::FRotator now = E::GetControlRotation(pc);
    const ue_wrap::FVector eye = E::GetCameraLocation();
    float best = 0.f, side = 0.f;
    for (const float turn : {90.f, -90.f}) {
        float ahead = 0.f;
        for (int step = 0; step <= kTurnSteps; ++step) {
            ahead = ClearAhead(me, eye, now.Yaw + turn * static_cast<float>(step) / kTurnSteps);
            if (ahead < 0.f) return Invalid("the room about the guest could not be traced");
            if (ahead < kHoldCm + kSwingCm) break;
        }
        if (ahead < kHoldCm + kSwingCm || ahead <= best) continue;
        best = ahead;
        side = turn;
    }
    if (side == 0.f) return Invalid("no quarter turn of the guest's view has room for the drag");
    E::SetControlRotation(pc, ue_wrap::FRotator{0.f, now.Yaw + side, 0.f});
    Fact("carrying the drag eid %u; the view turns %.0f degrees, %.0f cm free ahead there", g_drag, side, best);
    g_rest = Rest{};
    ClientGo(CSt::Hold);
}

// The view and the drag, here at `at`, are at rest: the drag must hang where this player looks. Then the arm's own end of
// the carry.
void JudgeHold(void* me, const ue_wrap::FVector& at) {
    g_from = HoldPoint();
    g_eye = E::GetCameraLocation();
    g_yaw = E::GetCameraRotation().Yaw;
    const float off = std::hypot(at.X - g_from.X, at.Y - g_from.Y, at.Z - g_from.Z);
    Fact("the drag hangs %.0f cm off the point the guest looks at", off);
    if (off > kFollowCm) return Fail("the carried drag hangs %.0f cm off the point the guest looks at", off);
    if (Falls()) {
        if (!E::SetMainPlayerRagdollMode(me, /*ragdoll=*/true, /*passOut=*/false, /*death=*/false))
            return Invalid("the guest did not fall");
    } else if (!DR::PressInputEvent(me, Throws() ? g_firePress : g_usePress)) {
        return Invalid("the press through the input stub did not run");
    }
    ClientGo(CSt::WaitLanded);
}

}  // namespace

void LiftHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0 || CountDrags().all > 0) return Invalid("the host's world already holds an Erie");
        if (!LayPropInTheOpen(L"prop_erieHold_C")) return Invalid("no Erie hold could be laid on open ground");
        return HostGo(HS::WaitNamed);
    case HS::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        Say(s, kData | n.eid);
        Fact("named eid %u to the client", n.eid);
        return HostGo(HS::WaitActed);
    }
    case HS::WaitActed:
        return WatchCarry(s);
    case HS::Judge:
        return JudgeHost();
    }
}

void LiftClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        return ClientGo(CSt::WaitWord);
    case CSt::WaitWord:
        g_eid = NamedEid();
        if (!g_eid) {
            g_clientWait.Late("the host never named its Erie", kBoundMs * 2);
            return;
        }
        return ClientGo(CSt::WaitMirror);
    case CSt::WaitMirror: {
        void* const copy = MirrorOf(g_eid, kErieType);
        if (!copy) {
            g_clientWait.Late("the host's Erie never stood here as a mirror");
            return;
        }
        return StartWalk(copy);
    }
    case CSt::Walk: {
        if (g_walk && g_walk->state.load() == 0) {
            g_clientWait.Late("the walk to the Erie never ended", static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000);
            return;
        }
        if (!g_walk || g_walk->state.load() != 1) return Invalid("the walk to the Erie did not arrive");
        void* const copy = MirrorOf(g_eid, kErieType);
        ue_wrap::FVector a{}, b{};
        if (!copy || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(copy, b))
            return Invalid("the mirrored Erie left this client's world during the walk");
        if (std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z) > kActDistCm) return StartWalk(copy);
        return PickUp(copy, me);
    }
    case CSt::WaitCarry: {
        const PE::dev::Counts& c = PE::dev::Read();
        if (c.replies[kTake] != g_repliesBase && !c.lastGranted) return Fail("the host refused the guest's pick-up");
        g_drag = EC::CarriedEid();
        if (!g_drag || !MirrorOf(g_drag, kDragType)) {
            g_clientWait.Late("the host never said that this guest carries a drag, or the drag never stood here");
            return;
        }
        if (MirrorOf(g_eid, kErieType)) {   // its end rides behind the drag's birth
            g_clientWait.Late("the picked-up Erie's mirror still stands here");
            return;
        }
        if (Leaves()) {
            Fact("carrying the drag eid %u; leaving", g_drag);
            g_c = CSt::Done;
            return coop::dev::drill_peer::LeaveForRejoin("erie drill: the guest leaves with the Erie in its hand");
        }
        return Turn(me);
    }
    case CSt::Hold: {
        if (EC::CarriedEid() != g_drag) return Fail("the drag left the guest's hand before the guest let it go");
        void* const drag = MirrorOf(g_drag, kDragType);
        ue_wrap::FVector at{};
        if (!drag || !E::TryGetActorLocation(drag, at)) return Fail("the carried drag does not stand here as a mirror");
        if (!AtRest(at)) {
            g_clientWait.Late("the view and the carried drag never came to rest");
            return;
        }
        return JudgeHold(me, at);
    }
    case CSt::WaitLanded: {
        const Counted n = CountLiving();
        void* const erie = !EC::CarriedEid() && n.eid && n.eid != g_eid ? MirrorOf(n.eid, kErieType) : nullptr;
        ue_wrap::FVector at{};
        if (!erie || !E::TryGetActorLocation(erie, at)) {
            g_clientWait.Late(EC::CarriedEid() ? "the host never said that the carry ended"
                                               : "the Erie the drag lands as never stood here");
            return;
        }
        const float away = std::hypot(at.X - g_from.X, at.Y - g_from.Y);
        Fact("the Erie stands here again as eid %u, %.0f cm from under the hold", n.eid, away);
        if (n.all != 1) return Fail("%d living Eries stand here after one was carried", n.all);
        if (Throws()) {
            if (away <= kNearCm) return Fail("the thrown Erie landed %.0f cm away: it was not thrown", away);
            const float off = YawOff(std::atan2(at.Y - g_eye.Y, at.X - g_eye.X) / kRadPerDeg, g_yaw);
            Fact("the thrown Erie landed %.0f degrees off where the guest looked", off);
            if (off > kAheadDeg) return Fail("the thrown Erie landed %.0f degrees off where the guest looked", off);
        }
        if (CurrentArm() == Arm::Pickup && away > kNearCm) return Fail("the Erie let go landed %.0f cm away", away);
        Say(s, kActed);
        g_c = CSt::Done;
        return;
    }
    case CSt::Done:
        return;
    }
}

void LiftOnDisconnect() {
    if (g_walk) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

}  // namespace coop::dev::erie_drill::detail
