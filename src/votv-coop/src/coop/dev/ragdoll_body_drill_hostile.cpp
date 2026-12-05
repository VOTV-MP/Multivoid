// coop/dev/ragdoll_body_drill_hostile.cpp -- the ragdoll drill's hostile arm (see coop/dev/ragdoll_body_drill.h): the client forges
// ragdoll poses through its own outbound stream (Session::SetLocalRagdollPose holds a pose and resends it every send round) and the
// HOST judges the receive rules of session_streams.cpp at each one. The shape is hostile_drill's: the sender attacks, the receiver
// judges. One pose is held per step, and the host decides when SIX fresh ordinary poses of the client arrived after it was
// announced, so the forged datagram, sent in the same rounds, has been through the receive check (an event of the stream, no clock):
//   0 a plain pose (the positive control: it must arrive, or the arm is INVALID)
//   1 a NaN pelvis: refused, never stored
//   2 a 1e6 cm/s linear velocity: scaled to the 5000 cm/s cap, the pose kept, the counter up
//   3 an angular velocity over the cap: scaled to kMaxRagdollAngVelDeg, the pose kept, the counter up

#include "ragdoll_body_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/net/ragdoll_pose_clamp.h"
#include "coop/net/session.h"

#include <cmath>
#include <limits>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace PC = coop::net::ragdoll_pose_clamp;
using coop::net::RagdollPoseSnapshot;

constexpr int kSteps = 4, kFreshPoses = 6;
constexpr uint64_t kReadyBoundMs = 300000, kStepBoundMs = 60000;
constexpr float kForgedX = 1000.f;  // step k's pelvis X is kForgedX + k, its identity in the host's stream slot

bool g_readySent = false, g_started = false, g_sentHold = false, g_judging = false;
int g_k = 0;
uint32_t g_posesAtHold = 0, g_linAtHold = 0, g_angAtHold = 0;
uint64_t g_startMs = 0, g_holdMs = 0;

RagdollPoseSnapshot Forge(int k) {
    RagdollPoseSnapshot p{};
    p.x = kForgedX + static_cast<float>(k);
    p.y = 2000.f;
    p.z = 300.f;
    p.linVelX = 10.f;
    if (k == 1) p.z = std::numeric_limits<float>::quiet_NaN();
    if (k == 2) p.linVelX = 1.0e6f;
    if (k == 3) p.angVelX = 1.0e5f;
    return p;
}

float Len(float x, float y, float z) { return std::sqrt(x * x + y * y + z * z); }

// The host's judge of step k, at the sixth fresh pose after its hold. False after a verdict.
bool Judge(int k) {
    RagdollPoseSnapshot s{};
    const bool have = Session() && Session()->TryGetRemoteRagdollPose(1, s, nullptr);
    const bool identified = have && std::fabs(s.x - (kForgedX + static_cast<float>(k))) < 0.5f;
    if (k == 0) {
        if (!identified) {
            Invalid("hostile: the plain control pose never arrived, so the forged ones cannot be judged");
            return false;
        }
        Fact("control ok: a plain forged pose reaches the stream slot");
        return true;
    }
    if (k == 1) {
        if (identified || (have && !std::isfinite(s.z))) {
            Fail("hostile: a pose with a NaN pelvis was stored (x %.0f)", static_cast<double>(s.x));
            return false;
        }
        Fact("NaN ok: the pose with a NaN pelvis was refused, the slot still holds x %.0f", have ? static_cast<double>(s.x) : -1.0);
        return true;
    }
    const bool lin = k == 2;
    const float mag = lin ? Len(s.linVelX, s.linVelY, s.linVelZ) : Len(s.angVelX, s.angVelY, s.angVelZ);
    const float cap = lin ? coop::net::kMaxRagdollLinVelCms : coop::net::kMaxRagdollAngVelDeg;
    const uint32_t counted = PC::Clamped(lin ? PC::Cap::Linear : PC::Cap::Angular);
    if (!identified) {
        Fail("hostile: the over-cap %s pose was refused: the receive caps scale and keep the pose", lin ? "linear" : "angular");
        return false;
    }
    if (mag > cap + 0.5f) {
        Fail("hostile: the over-cap %s velocity was stored as %.0f, over its cap %.0f", lin ? "linear" : "angular", static_cast<double>(mag),
             static_cast<double>(cap));
        return false;
    }
    if (counted <= (lin ? g_linAtHold : g_angAtHold)) {
        Fail("hostile: the over-cap %s pose was stored under the cap and no clamp was counted", lin ? "linear" : "angular");
        return false;
    }
    Fact("%s ok: the forged velocity was scaled to %.0f (cap %.0f), the pose kept at x %.0f, clamps counted %u", lin ? "linear" : "angular",
         static_cast<double>(mag), static_cast<double>(cap), static_cast<double>(s.x), counted);
    return true;
}

void ClientTick() {
    if (!g_started) {
        if (!Ready()) {
            if (NowMs() - g_startMs > kReadyBoundMs) Invalid("this peer's world never became ready");
            return;
        }
        if (!g_readySent) {
            g_readySent = true;
            Tell(Word::Ready, 0, 0);
        }
        if (!Heard(Word::Ready, 0)) return;
        g_started = true;
    }
    if (g_k >= kSteps) return;
    if (!g_sentHold) {
        Session()->SetLocalRagdollPose(true, Forge(g_k));
        Tell(Word::Hold, 0, g_k);
        g_sentHold = true;
        g_holdMs = NowMs();
        Fact("holding forged pose %d", g_k);
        return;
    }
    if (Heard(Word::Next, g_k)) {
        ++g_k;
        g_sentHold = false;
        if (g_k >= kSteps) Session()->SetLocalRagdollPose(false, RagdollPoseSnapshot{});
    } else if (NowMs() - g_holdMs > kStepBoundMs) {
        Invalid("the host never answered forged pose %d", g_k);
    }
}

void HostTick() {
    if (!g_started) {
        if (!Ready()) {
            if (NowMs() - g_startMs > kReadyBoundMs) Invalid("this peer's world never became ready");
            return;
        }
        if (!g_readySent) {
            g_readySent = true;
            Tell(Word::Ready, 1, 0);
        }
        if (!Heard(Word::Ready, 0)) return;
        g_started = true;
        return;
    }
    if (g_k >= kSteps) return;
    if (!g_judging) {
        if (!Heard(Word::Hold, g_k)) return;
        g_judging = true;
        g_posesAtHold = PosesOf(1);
        g_linAtHold = PC::Clamped(PC::Cap::Linear);
        g_angAtHold = PC::Clamped(PC::Cap::Angular);
        g_holdMs = NowMs();
        return;
    }
    if (PosesOf(1) < g_posesAtHold + kFreshPoses) {
        if (NowMs() - g_holdMs > kStepBoundMs) Invalid("hostile: no ordinary pose of the client followed forged pose %d", g_k);
        return;
    }
    if (!Judge(g_k)) return;
    Tell(Word::Next, 1, g_k);
    g_judging = false;
    if (++g_k >= kSteps)
        Pass("forged ragdoll poses: a NaN pelvis refused, a 1e6 cm/s linear velocity scaled to %.0f, an angular velocity scaled to %.0f, both "
             "poses kept (%u and %u clamps counted)", static_cast<double>(coop::net::kMaxRagdollLinVelCms),
             static_cast<double>(coop::net::kMaxRagdollAngVelDeg), PC::Clamped(PC::Cap::Linear), PC::Clamped(PC::Cap::Angular));
}

}  // namespace

void HostileTick() {
    if (g_startMs == 0) g_startMs = NowMs();
    if (IsHost()) HostTick();
    else ClientTick();
}

void HostileReset() {
    g_readySent = g_started = g_sentHold = g_judging = false;
    g_k = 0;
    g_startMs = g_holdMs = 0;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
