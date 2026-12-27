// coop/dev/erie_drill_lift.cpp -- the Erie drill's arms of a guest that carries the living Erie: pickup, pickup-throw and
// pickup-fall. See coop/dev/erie_drill.h.
//
// The host lays an Erie hold and names the Erie. The client walks to its mirror by the director and calls the copy's own
// pick-up, the call the use menu makes. Once the host's word says it carries a drag, the client turns its view a quarter
// round and levels it, and after a set time the drag it sees must hang where it looks. It then lets go by the use key's own
// press, throws by the fire key's, or falls by the game's own ragdoll verb. The Erie the drag lands as is measured against
// where the client stood, and the host judges its own world last: one Erie, no drag, and the hold ended the arm's way.

#include "erie_drill_detail.h"

#include "coop/creatures/erie_carry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_erie.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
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
constexpr float kFollowCm = 60.f;       // how far off the point it looks at the drag may hang once the view stands still
constexpr uint64_t kHoldMs = 3000;      // how long the drag is held after the turn before it is judged
constexpr uint64_t kFellMs = 10000;     // a guest that has lain this long and still carries is judged
constexpr float kNearCm = 150.f;        // an Erie let go lands no farther from under the hold point than this, and a thrown
                                        // one farther
constexpr int kTake = static_cast<int>(PE::Op::Take);

bool Throws() { return CurrentArm() == Arm::PickupThrow; }
bool Falls() { return CurrentArm() == Arm::PickupFall; }

enum class HS { Start, WaitNamed, WaitActed, Judge };
HS g_h = HS::Start;
Wait g_hostWait;

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

// The guest's act is over: the hold ended the arm's way, once, and one Erie stands in the host's world.
void JudgeHost() {
    const EC::dev::Counts& c = EC::dev::Read();
    const uint32_t wanted = Falls() ? c.holderGone : Throws() ? c.thrown : c.dropped;
    if (c.taken != 1 || wanted != 1)
        return Fail("the hold did not end the arm's way once (taken %u, let go %u, thrown %u, the holder gone %u, the drag gone %u)",
                    c.taken, c.dropped, c.thrown, c.holderGone, c.gone);
    const int living = CountLiving().all, drags = CountDrags().all;
    if (living > 1) return Fail("%d living Eries stand after one was carried", living);
    if (living != 1 || drags) {   // still in the air, or not in the object index yet
        g_hostWait.Late("the carried Erie never stood again in the host's world");
        return;
    }
    Pass(Falls()    ? "the guest fell and the Erie it carried left its hand and landed"
         : Throws() ? "the guest carried the host's Erie by its view and threw it: it landed away as one Erie"
                    : "the guest carried the host's Erie by its view and let it go: one Erie stands where it fell");
}

enum class CSt { WaitReady, WaitWord, WaitMirror, Walk, WaitCarry, Hold, WaitLanded, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
std::shared_ptr<DR::BackgroundWalk> g_walk;
uint32_t g_eid = 0, g_drag = 0;
int g_walks = 0;
uint32_t g_repliesBase = 0;
ue_wrap::FVector g_from{};   // the point the client held the drag at as it let go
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
    constexpr float d2r = 3.14159265f / 180.f;
    const float cp = std::cos(rot.Pitch * d2r);
    return {eye.X + cp * std::cos(rot.Yaw * d2r) * kHoldCm, eye.Y + cp * std::sin(rot.Yaw * d2r) * kHoldCm,
            eye.Z + std::sin(rot.Pitch * d2r) * kHoldCm};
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

void Turn(void* me) {
    void* const pc = E::GetController(me);
    if (!pc) return Invalid("the guest has no controller to turn");
    const ue_wrap::FRotator now = E::GetControlRotation(pc);
    E::SetControlRotation(pc, ue_wrap::FRotator{0.f, now.Yaw + 90.f, 0.f});
    Fact("carrying the drag eid %u; the view turns a quarter round", g_drag);
    ClientGo(CSt::Hold);
}

// The drag has been held since the turn: it must hang where this player looks. Then the arm's own end of the carry.
void JudgeHold(void* me) {
    void* const drag = MirrorOf(g_drag, kDragType);
    ue_wrap::FVector at{};
    if (!drag || !E::TryGetActorLocation(drag, at)) return Fail("the carried drag does not stand here as a mirror");
    g_from = HoldPoint();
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
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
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
        if (!Heard(kActed)) {
            g_hostWait.Late("the client never ended its carry", kBoundMs * 4);
            return;
        }
        HostGo(HS::Judge);
        [[fallthrough]];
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
        return Turn(me);
    }
    case CSt::Hold:
        if (EC::CarriedEid() != g_drag) return Fail("the drag left the guest's hand before the guest let it go");
        if (::GetTickCount64() - g_clientWait.at < kHoldMs) return;
        return JudgeHold(me);
    case CSt::WaitLanded: {
        const Counted n = CountLiving();
        void* const erie = !EC::CarriedEid() && n.eid && n.eid != g_eid ? MirrorOf(n.eid, kErieType) : nullptr;
        ue_wrap::FVector at{};
        if (Falls() && EC::CarriedEid() == g_drag && ::GetTickCount64() - g_clientWait.at > kFellMs)
            return Fail("the guest fell and still carries the drag");
        if (!erie || !E::TryGetActorLocation(erie, at)) {
            g_clientWait.Late(EC::CarriedEid() ? "the host never said that the carry ended"
                                               : "the Erie the drag lands as never stood here");
            return;
        }
        const float away = std::hypot(at.X - g_from.X, at.Y - g_from.Y);
        Fact("the Erie stands here again as eid %u, %.0f cm from under the hold", n.eid, away);
        if (n.all != 1) return Fail("%d living Eries stand here after one was carried", n.all);
        if (Throws() && away <= kNearCm) return Fail("the thrown Erie landed %.0f cm away: it was not thrown", away);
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
