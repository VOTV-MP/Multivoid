// coop/voice/voice_walls.cpp -- see coop/voice/voice_walls.h.

#include "coop/voice/voice_walls.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/voice/wall_paths.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"

#include <chrono>
#include <cmath>

namespace coop::voice::walls {
namespace {

namespace R = ue_wrap::reflection;

constexpr double kAskEveryMs = 100.0;
constexpr double kStaleMs = 1000.0;   // not heard for this long: the old answer is of another place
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

bool Blocked(void* listener, const ue_wrap::FVector& from, const ue_wrap::FVector& to, void* const* ignore, int ignoreCount,
             ue_wrap::FVector& at) {
    ue_wrap::trace::Hit hit{};
    if (!ue_wrap::trace::LineHitChannel(listener, from, to, kVisibility, ignore, ignoreCount, &hit) || !hit.blocked) return false;
    // The map's invisible bounds stop no sound (coop/comms/ping skips them too).
    if (hit.actor && R::NameEquals(R::NameOf(R::ClassOf(hit.actor)), L"borders_C")) return false;
    at = hit.point;
    return true;
}

float Ask(void* listener, const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, void* const* ignore, int ignoreCount) {
    // [dev] the red of the drill's door step: every answer is a wall.
    static const bool red = coop::config::ResolveFlag(::coop::config_registry::rows::voice_walls_ask_one);
    if (red) return 1.f;
    if (!listener) return 0.f;
    return WallObstruction(ear, mouth, [&](const ue_wrap::FVector& from, const ue_wrap::FVector& to, ue_wrap::FVector& at) {
        return Blocked(listener, from, to, ignore, ignoreCount, at);
    });
}

float Update(int slot, void* listener, const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, void* const* ignore, int ignoreCount,
             bool mayAsk) {
    if (slot < 0 || slot >= coop::players::kMaxPeers || !listener) return 0.f;
    State& s = g_state[slot];
    const double now = NowMs();
    const bool fresh = s.askedAt == 0 || now - s.easedAt > kStaleMs;
    if (fresh && !mayAsk) return 0.f;   // its turn has not come: there is no answer of this place yet
    if (mayAsk) {
        s.askedAt = now;
        s.target = Ask(listener, ear, mouth, ignore, ignoreCount);
    }
    s.now = fresh ? s.target : s.now + (s.target - s.now) * static_cast<float>(1.0 - std::exp(-(now - s.easedAt) / kEaseMs));
    s.easedAt = now;
    return s.now;
}

// The longest unasked wins, a slot never asked (askedAt 0) before all others. So no heard slot waits for ever, also when one turn a
// tick is not enough to ask each of them within kStaleMs.
int Due(const bool (&heard)[coop::players::kMaxPeers]) {
    const double now = NowMs();
    int due = -1;
    double oldest = 0;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (!heard[slot]) continue;
        const double at = g_state[slot].askedAt;
        if (at != 0 && now - at < kAskEveryMs) continue;
        if (due >= 0 && at >= oldest) continue;
        due = slot;
        oldest = at;
    }
    return due;
}

void Reset(int slot) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_state[slot] = State{};
}

}  // namespace coop::voice::walls
