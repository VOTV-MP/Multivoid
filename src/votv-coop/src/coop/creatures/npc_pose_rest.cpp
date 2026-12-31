// coop/creatures/npc_pose_rest.cpp -- see coop/creatures/npc_pose_rest.h.

#include "coop/creatures/npc_pose_rest.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"

#include <windows.h>

#include <cmath>
#include <unordered_map>

namespace coop::npc_pose_rest {
namespace {

namespace N = coop::net;

// A change under these is no change: an idle animation's sway and a float's noise, not a move anyone sees.
constexpr float kMoveCm = 2.f;
constexpr float kTurnDeg = 1.f;
constexpr float kSpeedCms = 2.f;
constexpr float kLookCm = 5.f;

struct Rest {
    N::EntityPoseSnapshot at{};   // the pose the last change was judged at: a slow drift adds up against it
    uint64_t changedMs = 0;
    uint64_t againMs = 0;         // the last stretch of its rest began here
    uint64_t second = 0;          // the second of its own it was last read in (Second)
    Counts counts;
};
std::unordered_map<uint32_t, Rest> g_rest;

// The second a creature is in, its seconds shifted by its id, so a resting crowd does not share one tick.
uint64_t Second(uint32_t id, uint64_t now) {
    return (now + id * 37ull % kEveryMs) / kEveryMs;
}

// The drill's red arm: every pose goes.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::npc_pose_rest_off);
    return off;
}

bool Turned(float a, float b) { return std::fabs(std::remainder(a - b, 360.f)) > kTurnDeg; }

bool Apart(float dx, float dy, float dz, float cm) { return dx * dx + dy * dy + dz * dz > cm * cm; }

bool Changed(const N::EntityPoseSnapshot& a, const N::EntityPoseSnapshot& b) {
    if (a.stateBits != b.stateBits || a.kerfState != b.kerfState || a.kerfFace != b.kerfFace) return true;
    if (Apart(a.x - b.x, a.y - b.y, a.z - b.z, kMoveCm) || Turned(a.yaw, b.yaw)) return true;
    if (std::fabs(a.speed - b.speed) > kSpeedCms) return true;
    if ((a.stateBits & N::kEntityPoseBitHasLookAt) &&
        Apart(a.lookAtX - b.lookAtX, a.lookAtY - b.lookAtY, a.lookAtZ - b.lookAtZ, kLookCm))
        return true;
    return (a.stateBits & N::kEntityPoseBitHasBodyYaw) && Turned(a.bodyYaw, b.bodyYaw);
}

}  // namespace

bool Due(const N::EntityPoseSnapshot& snap) {
    const uint64_t now = ::GetTickCount64();
    const auto [it, first] = g_rest.try_emplace(snap.elementId);
    Rest& r = it->second;
    if (first || Changed(snap, r.at)) {
        r.at = snap;
        r.changedMs = now;
        r.second = Second(snap.elementId, now);
        r.againMs = 0;
    }
    // The first read in each new second of its own begins a stretch, so a slow host skips none and a hitch does not
    // bring a crowd onto one tick.
    if (const uint64_t second = Second(snap.elementId, now); second != r.second) {
        r.second = second;
        r.againMs = now;
    }
    ++r.counts.offered;
    const bool due = Off() || now - r.changedMs < kHoldMs || now - r.againMs < kKeepaliveMs;
    if (due) ++r.counts.due;
    return due;
}

void Tell(uint32_t elementId) {
    if (const auto it = g_rest.find(elementId); it != g_rest.end()) it->second.changedMs = ::GetTickCount64();
}

void Trim(size_t tracked) {
    // Cleared whole: a creature still here is only taken for changed, and goes for one more kHoldMs.
    if (g_rest.size() > 2 * tracked + 64) g_rest.clear();
}

Counts CountsOf(uint32_t elementId) {
    const auto it = g_rest.find(elementId);
    return it == g_rest.end() ? Counts{} : it->second.counts;
}

}  // namespace coop::npc_pose_rest
