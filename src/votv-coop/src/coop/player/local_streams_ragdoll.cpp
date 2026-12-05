// coop/player/local_streams_ragdoll.cpp -- the local player's ragdoll physics stream (see coop/player/local_streams.h):
// the pelvis sampler and its recover edge.

#include "coop/player/local_streams_ragdoll.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdint>

namespace coop::local_streams {

namespace {
// The ragdoll-physics edge state, file scope; cleared by ResetRagdollStream at each session start.
bool g_wasRagdolling = false;
uint64_t g_ragdollEmitCount = 0;
}  // namespace

void ResetRagdollStream() {
    g_wasRagdolling = false;
    g_ragdollEmitCount = 0;
}

void TickRagdollStream(coop::net::Session& session, void* local) {
    // The ragdoll physics stream: while the native ragdoll exists (the C key, a faint, a KO) the
    // pelvis world transform and velocities are published so each peer's mirror slaves its pelvis
    // to the real ragdoll instead of simulating its own flop; the read returns false when not
    // ragdolling, so the active-to-idle transition is the recover edge.
    ue_wrap::FVector rdLoc{}, rdLin{}, rdAng{};
    ue_wrap::FRotator rdRot{};
    if (ue_wrap::engine::ReadLocalRagdollPelvisPhysics(local, rdLoc, rdRot, rdLin, rdAng)) {
        coop::net::RagdollPoseSnapshot rp{};
        rp.x = rdLoc.X; rp.y = rdLoc.Y; rp.z = rdLoc.Z;
        // The rotation normalised at the wire boundary; the velocities go raw.
        rp.pitch = ue_wrap::NormalizeAxis(rdRot.Pitch);
        rp.yaw   = ue_wrap::NormalizeAxis(rdRot.Yaw);
        rp.roll  = ue_wrap::NormalizeAxis(rdRot.Roll);
        rp.linVelX = rdLin.X; rp.linVelY = rdLin.Y; rp.linVelZ = rdLin.Z;
        rp.angVelX = rdAng.X; rp.angVelY = rdAng.Y; rp.angVelZ = rdAng.Z;
        session.SetLocalRagdollPose(true, rp);
        g_wasRagdolling = true;
        const uint64_t n = ++g_ragdollEmitCount;
        if (n <= 3 || (n % 60) == 0) {
            const float linMag = std::sqrt(rdLin.X * rdLin.X + rdLin.Y * rdLin.Y + rdLin.Z * rdLin.Z);
            UE_LOGI("net: RagdollPose emit #%llu -> pelvis(%.0f, %.0f, %.0f) rot(%.0f, %.0f, %.0f) |linVel|=%.0f cm/s",
                    static_cast<unsigned long long>(n),
                    rp.x, rp.y, rp.z, rp.pitch, rp.yaw, rp.roll, linMag);
        }
    } else if (g_wasRagdolling) {
        session.SetLocalRagdollPose(false, {});
        g_wasRagdolling = false;
        UE_LOGI("net: RagdollPose stream STOP (local player recovered)");
    }
}

}  // namespace coop::local_streams
