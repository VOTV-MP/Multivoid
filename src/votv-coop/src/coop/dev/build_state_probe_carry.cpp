// coop/dev/build_state_probe_carry.cpp -- what the carried-pair rounds of the building-state probe (the third and fourth nail
// rounds) share: a box's place and the prop lane's view of it, the lift of a held box's view, and a bounded wait on a peer's
// signal. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/net/net_clock.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <cstdio>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PD = coop::prop_drive_host;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

constexpr uint64_t kPollMs = 250;
constexpr float    kLiftViewPitchDeg = 15.f;

}  // namespace

std::string Loc(void* actor) {
    ue_wrap::FVector v{};
    if (!actor || !R::IsLive(actor) || !E::TryGetActorLocation(actor, v)) return "gone";
    char b[96];
    std::snprintf(b, sizeof(b), "(%.1f,%.1f,%.1f)", static_cast<double>(v.X), static_cast<double>(v.Y),
                  static_cast<double>(v.Z));
    return b;
}

const char* CauseName(PD::CoastCause cause) {
    switch (cause) {
    case PD::CoastCause::Verb:     return "Verb";
    case PD::CoastCause::LetGo:    return "LetGo";
    case PD::CoastCause::BodyPush: return "BodyPush";
    case PD::CoastCause::Joined:   return "Joined";
    case PD::CoastCause::Pried:    return "Pried";
    case PD::CoastCause::Woken:    return "Woken";
    case PD::CoastCause::Event:    return "Event";
    }
    return "unknown";
}

bool LocOf(void* actor, ue_wrap::FVector& v) { return actor && R::IsLive(actor) && E::TryGetActorLocation(actor, v); }

std::string BodyOf(void* actor, uint32_t eid) {
    if (!actor || !R::IsLive(actor)) return "gone";
    const PD::DriveContext ctx = PD::ContextOf(actor, eid);
    PD::CoastCause cause{};
    const bool hasCause = eid && PD::OpenCoastCause(eid, cause);
    char b[220];
    std::snprintf(b, sizeof(b), "drive=%s gen=%u driven=%d cause=%s inHand=%d %s", ctx.open ? "open" : "closed",
                  static_cast<unsigned>(ctx.gen), PD::IsDriven(actor) ? 1 : 0,
                  hasCause ? CauseName(cause) : "none",
                  PD::InAHand(actor) ? 1 : 0, MotionOf(actor).c_str());
    return b;
}

std::string MotionOf(void* actor) {
    ue_wrap::FVector lin{}, ang{};
    char speed[24] = "unread";
    if (E::GetActorRootPhysicsVelocity(actor, lin, ang))
        std::snprintf(speed, sizeof(speed), "%.1f",
                      static_cast<double>(std::sqrt(lin.X * lin.X + lin.Y * lin.Y + lin.Z * lin.Z)));
    char b[64];
    std::snprintf(b, sizeof(b), "awake=%d speed=%s cm/s", E::ReadActorRootBodyAwake(actor), speed);
    return b;
}

uint32_t EidOf(void* actor) {
    const auto id = coop::prop_element_tracker::GetPropElementIdForActor(actor);
    return id == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(id);
}

void RaiseView(void* player) {
    if (void* ctrl = player ? E::GetController(player) : nullptr) {
        ue_wrap::FRotator view = E::GetControlRotation(ctrl);
        view.Pitch = kLiftViewPitchDeg;
        E::SetControlRotation(ctrl, view);
    }
}

bool PushRoot(void* actor, float cmPerS) {
    void* root = E::RootComponentOf(actor);
    void* fn = FnOf(root, L"AddImpulse");
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<ue_wrap::FVector>(L"Impulse", ue_wrap::FVector{0.f, cmPerS, 0.f}) &&
           f.Set<bool>(L"bVelChange", true) && ue_wrap::Call(root, f);
}

bool PollDue(PeerWait& w, uint64_t nowMs) {
    if (nowMs < w.nextPollMs) return false;
    w.nextPollMs = nowMs + kPollMs;
    return true;
}

int AwaitPeer(PeerWait& w, const char* act, const char* signal, const char* what, uint64_t boundMs) {
    const uint64_t now = coop::net::NowMs();
    if (w.startMs == 0) w.startMs = now;
    if (PollDue(w, now) && PS::Peek(signal, w.text)) {
        w.startMs = 0;
        return 1;
    }
    if (now - w.startMs >= boundMs) {
        w.startMs = 0;
        Unmeasured(act, "%s never came", what);
        return -1;
    }
    return 0;
}

}  // namespace coop::dev::build_state_probe::detail
