// coop/creatures/roach_glide.cpp -- see coop/creatures/roach_glide.h.

#include "coop/creatures/roach_glide.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <algorithm>
#include <cmath>

namespace coop::roach_glide {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

// Further than this between two snapshots is not a walk (a roach the host's game set elsewhere): set, not walked.
constexpr float kWalkCm = 300.f;
// A pose this close to where the roach stands is not moved at all.
constexpr float kStillCm = 0.5f;
constexpr float kStillDeg = 0.5f;

struct Glide {
    void* comp;
    int32_t idx;
    float from[3], to[3];
    float qa[4], qb[4];
    float last[3];   // where the glide last set it (the dev step count)
};
std::vector<Glide> g_glides;
long long g_t0 = 0;
long long g_dur = 1;

bool g_devOn = false;
float g_devBig = 0.f;
DevSteps g_dev;
// [dev] each roach's last three snapshot rotations, newest first.
struct Turn {
    void* comp;
    int32_t idx;
    ue_wrap::FRotator to[3];
    int n;
};
std::vector<Turn> g_turns;

void NoteTurns(const std::vector<Target>& targets) {
    if (!g_devOn) return;
    for (const Target& t : targets) {
        auto it = std::find_if(g_turns.begin(), g_turns.end(),
                               [&t](const Turn& u) { return u.comp == t.comp && u.idx == t.idx; });
        if (it == g_turns.end()) it = g_turns.insert(it, Turn{t.comp, t.idx, {}, 0});
        it->to[2] = it->to[1];
        it->to[1] = it->to[0];
        it->to[0] = ue_wrap::FRotator{t.to.pitch, t.to.yaw, t.to.roll};
        it->n = std::min(it->n + 1, 3);
    }
}

void Count(const float a[3], const float b[3]) {
    if (!g_devOn) return;
    const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d < 0.01f) return;
    ++g_dev.steps;
    g_dev.movedCm += d;
    if (d > g_devBig) {
        ++g_dev.bigSteps;
        g_dev.bigMovedCm += d;
    }
}

bool Put(void* comp, const float loc[3], const ue_wrap::FRotator& rot) {
    return E::SetComponentWorldLocationAndRotation(comp, ue_wrap::FVector{loc[0], loc[1], loc[2]}, rot);
}

void ToQuat(const ue_wrap::FRotator& r, float q[4]) { E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, q[0], q[1], q[2], q[3]); }

// The shorter arc from a to b; a near-parallel pair is lerped and normalised, as UE's FQuat::Slerp does.
void Slerp(const float a[4], const float b[4], float t, float out[4]) {
    float cosom = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sign = cosom < 0.f ? -1.f : 1.f;
    cosom *= sign;
    float sa = 1.f - t, sb = t;
    if (cosom < 0.9999f) {
        const float omega = std::acos(cosom);
        const float inv = 1.f / std::sin(omega);
        sa = std::sin((1.f - t) * omega) * inv;
        sb = std::sin(t * omega) * inv;
    }
    sb *= sign;
    float n = 0.f;
    for (int i = 0; i < 4; ++i) {
        out[i] = sa * a[i] + sb * b[i];
        n += out[i] * out[i];
    }
    n = n > 0.f ? 1.f / std::sqrt(n) : 1.f;
    for (int i = 0; i < 4; ++i) out[i] *= n;
}

void SetOne(const Target& t) {
    const float to[3] = {t.to.x, t.to.y, t.to.z};
    if (g_devOn) {
        ue_wrap::FVector cur{};
        if (E::TryGetComponentLocation(t.comp, cur)) {
            const float at[3] = {cur.X, cur.Y, cur.Z};
            Count(at, to);
        }
    }
    Put(t.comp, to, ue_wrap::FRotator{t.to.pitch, t.to.yaw, t.to.roll});
}

}  // namespace

void Start(const std::vector<Target>& targets, long long nowMs, long long durMs) {
    NoteTurns(targets);
    g_glides.clear();
    g_t0 = nowMs;
    g_dur = std::max(1LL, durMs);
    for (const Target& t : targets) {
        if (!t.comp || !R::IsLiveByIndex(t.comp, t.idx)) continue;
        ue_wrap::FVector cur{};
        ue_wrap::FRotator rot{};
        if (!E::TryGetComponentLocation(t.comp, cur) || !E::TryGetComponentWorldRotation(t.comp, rot)) {
            SetOne(t);
            continue;
        }
        const ue_wrap::FRotator want{t.to.pitch, t.to.yaw, t.to.roll};
        const float dx = t.to.x - cur.X, dy = t.to.y - cur.Y, dz = t.to.z - cur.Z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > kWalkCm * kWalkCm) {
            SetOne(t);
            continue;
        }
        if (d2 < kStillCm * kStillCm && E::RotatorAngleDeg(rot, want) < kStillDeg) continue;
        Glide g{t.comp, t.idx, {cur.X, cur.Y, cur.Z}, {t.to.x, t.to.y, t.to.z}, {}, {}, {cur.X, cur.Y, cur.Z}};
        ToQuat(rot, g.qa);
        ToQuat(want, g.qb);
        g_glides.push_back(g);
    }
}

void Set(const std::vector<Target>& targets) {
    NoteTurns(targets);
    g_glides.clear();
    for (const Target& t : targets)
        if (t.comp && R::IsLiveByIndex(t.comp, t.idx)) SetOne(t);
}

void Frame(long long nowMs) {
    if (g_glides.empty()) return;
    const float a = std::clamp(static_cast<float>(nowMs - g_t0) / static_cast<float>(g_dur), 0.f, 1.f);
    for (Glide& g : g_glides) {
        if (!R::IsLiveByIndex(g.comp, g.idx)) continue;
        float at[3];
        for (int i = 0; i < 3; ++i) at[i] = g.from[i] + (g.to[i] - g.from[i]) * a;
        float q[4];
        Slerp(g.qa, g.qb, a, q);
        if (!Put(g.comp, at, E::QuatToRotator(q[0], q[1], q[2], q[3]))) continue;
        Count(g.last, at);
        for (int i = 0; i < 3; ++i) g.last[i] = at[i];
    }
    if (a >= 1.f) g_glides.clear();
}

void Clear() { g_glides.clear(); }

void DevBegin(float bigCm) {
    g_devOn = true;
    g_devBig = bigCm;
    g_dev = DevSteps{};
    g_turns.clear();
}

void DevSampleTurns(float tolDeg) {
    for (const Turn& t : g_turns) {
        ue_wrap::FRotator at{};
        if (t.n < 3 || !R::IsLiveByIndex(t.comp, t.idx) || !E::TryGetComponentWorldRotation(t.comp, at)) continue;
        const float span = std::max(E::RotatorAngleDeg(t.to[1], t.to[0]), E::RotatorAngleDeg(t.to[2], t.to[0]));
        const float past = E::RotatorAngleDeg(at, t.to[0]) - span;
        ++g_dev.turnsSampled;
        if (past > tolDeg) ++g_dev.turnsOff;
        g_dev.worstTurnDeg = std::max(g_dev.worstTurnDeg, past);
    }
}

DevSteps DevRead() { return g_dev; }

}  // namespace coop::roach_glide
