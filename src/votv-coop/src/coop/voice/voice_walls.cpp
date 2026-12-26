// coop/voice/voice_walls.cpp -- see coop/voice/voice_walls.h.

#include "coop/voice/voice_walls.h"

#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/voice/wall_paths.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"

#include <chrono>
#include <cmath>

namespace coop::voice::walls {
namespace {

constexpr double kAskEveryMs = 100.0;
constexpr double kStaleMs = 1000.0;   // not asked for this long: the old answer is of another place
constexpr double kEaseMs = 120.0;
// The Visibility channel, the one the player's own look uses: what it meets is solid to the eye, and a trigger volume is not.
constexpr uint8_t kVisibility = 0;

struct State {
    double askedAt = 0, easedAt = 0;   // 0 = never
    float  target = 0.f, now = 0.f;
};
State g_state[coop::players::kMaxPeers];

double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

float Update(int slot, void* listener, const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, void* const* ignore, int ignoreCount) {
    if (slot < 0 || slot >= coop::players::kMaxPeers || !listener) return 0.f;
    State& s = g_state[slot];
    const double now = NowMs();
    const bool fresh = s.askedAt == 0 || now - s.askedAt > kStaleMs;
    if (fresh || now - s.askedAt >= kAskEveryMs) {
        s.askedAt = now;
        s.target = WallObstruction(ear, mouth, [&](const ue_wrap::FVector& from, const ue_wrap::FVector& to, ue_wrap::FVector& at) {
            ue_wrap::trace::Hit hit{};
            if (!ue_wrap::trace::LineHitChannel(listener, from, to, kVisibility, ignore, ignoreCount, &hit) || !hit.blocked) return false;
            // The map's invisible bounds stop no sound (coop/comms/ping skips them too).
            if (hit.actor && ue_wrap::reflection::ClassNameOf(hit.actor) == L"borders_C") return false;
            at = hit.point;
            return true;
        });
    }
    s.now = fresh ? s.target : s.now + (s.target - s.now) * static_cast<float>(1.0 - std::exp(-(now - s.easedAt) / kEaseMs));
    s.easedAt = now;
    return s.now;
}

void Reset(int slot) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_state[slot] = State{};
}

}  // namespace coop::voice::walls
