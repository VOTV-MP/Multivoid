// coop/net/ragdoll_pose_clamp.cpp -- see coop/net/ragdoll_pose_clamp.h.

#include "coop/net/ragdoll_pose_clamp.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cmath>

namespace coop::net::ragdoll_pose_clamp {
namespace {

constexpr float kCapLowDeg = 10.f;  // the ragdoll drill's red `ragdoll_drill_cap_low`: the angular cap, far under an honest fall

std::atomic<uint32_t> g_clamped[2]{};
std::atomic<uint32_t> g_saidSlots[2]{};  // one bit per origin slot
// The two drill reds, read once at the session's start (ResetSession) so the net thread never resolves a row:
// `ragdoll_drill_no_clamp` applies no cap, and `ragdoll_drill_cap_low` lowers the angular one.
std::atomic<bool> g_noClamp{false};
std::atomic<float> g_angularCapDeg{kMaxRagdollAngVelDeg};

// Scale (x, y, z) to `limit` when its length is over it, and say so. The length is taken in double: a finite float's square
// can overflow a float, and a scale of limit/inf would zero the vector instead of capping it.
void ClampVector(int slot, Cap cap, float& x, float& y, float& z, float limit) {
    const double mag = std::sqrt(static_cast<double>(x) * x + static_cast<double>(y) * y + static_cast<double>(z) * z);
    if (!(mag > static_cast<double>(limit))) return;
    const double k = static_cast<double>(limit) / mag;
    x = static_cast<float>(x * k);
    y = static_cast<float>(y * k);
    z = static_cast<float>(z * k);
    const int c = static_cast<int>(cap);
    const uint32_t n = ++g_clamped[c];
    const uint32_t bit = slot >= 0 && slot < 32 ? (1u << slot) : 0u;
    if (bit == 0 || (g_saidSlots[c].fetch_or(bit) & bit) != 0) return;
    UE_LOGW("net: slot %d sent a ragdoll pose over the %s velocity cap (%.0f > %.0f %s): scaled down to the cap, the pose "
            "kept; said once for this slot this session (%u clamped so far over all slots)", slot,
            cap == Cap::Linear ? "linear" : "angular", mag, static_cast<double>(limit), cap == Cap::Linear ? "cm/s" : "deg/s", n);
}

}  // namespace

// Source clamps an over-cap velocity to sv_maxvelocity and keeps the move (gamemovement.cpp:3075); here the vector is scaled.
void Apply(int slot, RagdollPoseSnapshot& pose) {
    if (g_noClamp.load(std::memory_order_relaxed)) return;
    ClampVector(slot, Cap::Linear, pose.linVelX, pose.linVelY, pose.linVelZ, kMaxRagdollLinVelCms);
    ClampVector(slot, Cap::Angular, pose.angVelX, pose.angVelY, pose.angVelZ, g_angularCapDeg.load(std::memory_order_relaxed));
}

uint32_t Clamped(Cap cap) { return g_clamped[static_cast<int>(cap)].load(std::memory_order_relaxed); }

void ResetSession() {
    for (int c = 0; c < 2; ++c) {
        g_clamped[c].store(0, std::memory_order_relaxed);
        g_saidSlots[c].store(0, std::memory_order_relaxed);
    }
    g_noClamp.store(::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_no_clamp), std::memory_order_relaxed);
    g_angularCapDeg.store(
        ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_cap_low) ? kCapLowDeg : kMaxRagdollAngVelDeg,
        std::memory_order_relaxed);
}

}  // namespace coop::net::ragdoll_pose_clamp
