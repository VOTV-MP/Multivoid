// coop/dev/ragdoll_body_drill_asset.cpp -- the ragdoll drill's start and end checks (see coop/dev/ragdoll_body_drill.h). At the first ready,
// a game update that changed the physics asset is caught on the rig and not in the field. At an honest arm's end, the receive caps of
// a ragdoll pose's velocities (protocol.h kMaxRagdollLinVelCms, kMaxRagdollAngVelDeg) are judged against the falls it displayed: the
// caps are display bounds, and an honest fall that was scaled down to one means the bound is too low.

#include "ragdoll_body_drill_detail.h"

#include "coop/net/ragdoll_pose_clamp.h"
#include "coop/player/peer_ragdoll_asset.h"

namespace coop::dev::ragdoll_body_drill::detail {

namespace {

namespace PC = coop::net::ragdoll_pose_clamp;

uint32_t g_linAtStart = 0, g_angAtStart = 0;

// How many poses this session's counter has scaled down since `start`. The counters start over with a session, so a counter below its
// start is a new session's own count.
uint32_t Since(uint32_t now, uint32_t start) { return now >= start ? now - start : now; }

}  // namespace

bool CheckAsset() {
    if (!coop::peer_ragdoll_asset::Prepared()) {
        Fail("asset: the fallen peer's physics asset is not prepared (REFUSED, or it did not load, patch or pin: the "
             "peer_ragdoll_asset line at world-ready says which)");
        return false;
    }
    SayAssetSettings();
    g_linAtStart = PC::Clamped(PC::Cap::Linear);
    g_angAtStart = PC::Clamped(PC::Cap::Angular);
    return true;
}

bool CheckHonest() {
    const uint32_t lin = Since(PC::Clamped(PC::Cap::Linear), g_linAtStart);
    const uint32_t ang = Since(PC::Clamped(PC::Cap::Angular), g_angAtStart);
    if (lin == 0 && ang == 0) return true;
    Fail("honest: %u poses were scaled down to a velocity cap (linear %u, angular %u): the cap is below an honest fall", lin + ang, lin,
         ang);
    return false;
}

}  // namespace coop::dev::ragdoll_body_drill::detail
