// coop/dev/command_drill_goto_judge.cpp -- see coop/dev/command_drill_goto_judge.h.

#include "command_drill_goto_judge.h"  // co-located private header

#include "coop/session/teleport_client.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <cmath>
#include <cstdint>

namespace coop::dev::goto_judge {
namespace {

using Clock = std::chrono::steady_clock;
using ue_wrap::FVector;

constexpr float kStillCm = 10.f;   // a row this close to the last one is still
constexpr float kJumpCm = 150.f;   // a puppet that stands this far from where it stood at the send has landed
constexpr auto kBound = std::chrono::seconds(120);   // from the reply to the landing, and from it to the settle

bool g_armed = false, g_open = false, g_landed = false, g_own = false, g_host = false;
uint64_t g_base = 0;             // HostOrdersApplied() when the command was sent
uint32_t g_stamp = 0;            // the subject's pose-sample count at the last row
FVector g_from{}, g_dest{}, g_prev{};
int g_near = 0, g_still = 0;
float g_destCm = 0.f;
Clock::time_point g_since;       // the reply, then the landing

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

Verdict Late() { return Clock::now() - g_since > kBound ? Verdict::Bound : Verdict::Open; }

}  // namespace

void Arm(bool ownBody, bool hostBody, const FVector& from, uint32_t poseStamp) {
    g_armed = true;
    g_open = g_landed = false;
    g_own = ownBody;
    g_host = hostBody;
    g_base = coop::teleport_client::HostOrdersApplied();
    g_from = from;
    g_stamp = poseStamp;
    g_near = g_still = 0;
}

void Open(const FVector& dest) {
    if (!g_armed) return;
    g_open = true;
    g_dest = dest;
    g_destCm = Dist(g_from, dest);
    g_since = Clock::now();
}

Verdict Tick(const FVector& at, uint32_t poseStamp) {
    if (!g_open) return Verdict::Open;
    // An own body is read from the engine each frame: every row is fresh. A puppet's row is fresh when its stream
    // delivered a sample since the last one.
    const bool fresh = g_own || poseStamp != g_stamp;
    g_stamp = poseStamp;
    if (!g_landed) {
        const bool landed = g_own ? (g_host || coop::teleport_client::HostOrdersApplied() > g_base)
                                  : (fresh && Dist(at, g_from) > kJumpCm);
        if (!landed) return Late();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - g_since).count();
        UE_LOGI("[CMD-DRILL] the move landed %lld ms after the reply (%s)", static_cast<long long>(ms),
                g_own ? (g_host ? "the host's own move" : "this peer's apply of the order") : "a puppet jumped");
        g_landed = true;
        g_prev = at;
        g_since = Clock::now();
    } else if (!fresh) {
        return Late();
    }
    g_destCm = Dist(at, g_dest);
    const float step = Dist(at, g_prev);
    g_prev = at;
    g_near = g_destCm <= kNearCm ? g_near + 1 : 0;
    g_still = (g_destCm > kNearCm && step < kStillCm) ? g_still + 1 : 0;
    if (g_near >= kRows) return Verdict::Passed;
    if (g_still >= kRows) return Verdict::Failed;
    return Late();
}

bool Landed() { return g_landed; }
float DestCm() { return g_destCm; }

}  // namespace coop::dev::goto_judge
