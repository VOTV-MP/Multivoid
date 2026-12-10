// coop/dev/shots_drill_flight.cpp -- see coop/dev/shots_drill.h. The fireball arm's measure of the fireball's own flight on
// the shooter, from its birth to its end: does it fly the straight line a show copy would? The sampler finds the shooter's
// own fireball_C once the press has fired, reads its place every tick while it lives, and says one summary line when it is
// gone (the blast ends it). The measure decides nothing about the arm: a flight that never appears, or that outlives its
// bound, says INVALID.
//
// Straight is judged against the line a copy would fly: from the first place along the direction of the first
// kDirWindowMs of the flight (a copy has the report's origin and dir and flies at one speed). The summary also gives the
// deviation from the chord, the speed, the length of the path and the fall, so the lead reads the shape and not only a word.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace E = ue_wrap::engine;
using Vec   = ue_wrap::FVector;

namespace {

constexpr const wchar_t* kFireballClass = L"fireball_C";
constexpr float          kStraightCm    = 50.f;   // D6: within this of a straight line is straight
constexpr float          kDirWindowMs   = 100.f;  // the flight's direction is read over its first this-many ms
constexpr float          kWindow2sMs    = 2000.f; // the sheet's window, reported beside the whole life
constexpr std::chrono::seconds kFindBound = std::chrono::seconds(10);
constexpr std::chrono::seconds kLifeBound = std::chrono::seconds(8);
constexpr size_t         kMaxSamples    = 1024;

struct Sample {
    float t;  // ms since the fireball was first seen
    Vec   at;
};

struct Flight {
    bool                    found = false, finished = false;
    Clock::time_point       firedAt{}, seenAt{}, lastLogAt{};
    ue_wrap::CachedObjRef   ref;
    std::vector<Sample>     samples;
};
Flight g_f;

void* FindOne() {
    void* const cls = ue_wrap::object_index::ClassByName(kFireballClass);
    if (!cls) return nullptr;
    void* found = nullptr;
    ue_wrap::object_index::ForEachInstance(
        cls, [](void* ctx, void* obj, int32_t) { if (!*static_cast<void**>(ctx)) *static_cast<void**>(ctx) = obj; }, &found);
    return found;
}

float Len(const Vec& a) { return std::sqrt(a.X * a.X + a.Y * a.Y + a.Z * a.Z); }
Vec   Sub(const Vec& a, const Vec& b) { return {a.X - b.X, a.Y - b.Y, a.Z - b.Z}; }

// The distance of `p` from the line through `o` along the unit vector `u`.
float FromLine(const Vec& p, const Vec& o, const Vec& u) {
    const Vec d = Sub(p, o);
    const float along = d.X * u.X + d.Y * u.Y + d.Z * u.Z;
    return Len({d.X - u.X * along, d.Y - u.Y * along, d.Z - u.Z * along});
}

Vec Unit(const Vec& v) {
    const float n = Len(v);
    return n > 0.001f ? Vec{v.X / n, v.Y / n, v.Z / n} : Vec{0.f, 0.f, 0.f};
}

void Summarise(const Spec& sp, const char* ended) {
    g_f.finished = true;
    const std::vector<Sample>& s = g_f.samples;
    if (s.size() < 3) {
        Invalid("shooter", sp, "flight: the fireball was read %zu time(s), too few to judge a path (ended=%s)", s.size(), ended);
        return;
    }
    const Vec p0 = s.front().at, pn = s.back().at;
    // The direction a copy would fly: from the first place to the first sample at least kDirWindowMs on.
    Vec dirTo = pn;
    for (const Sample& x : s)
        if (x.t >= kDirWindowMs) { dirTo = x.at; break; }
    const Vec uRay   = Unit(Sub(dirTo, p0));
    const Vec uChord = Unit(Sub(pn, p0));
    float devRay = 0.f, devChord = 0.f, devRay2s = 0.f, path = 0.f, minZ = p0.Z;
    for (size_t i = 0; i < s.size(); ++i) {
        const float r = FromLine(s[i].at, p0, uRay);
        devRay        = std::max(devRay, r);
        if (s[i].t <= kWindow2sMs) devRay2s = std::max(devRay2s, r);
        devChord = std::max(devChord, FromLine(s[i].at, p0, uChord));
        minZ     = std::min(minZ, s[i].at.Z);
        if (i) path += Len(Sub(s[i].at, s[i - 1].at));
    }
    const float lifeMs = s.back().t;
    const float chord  = Len(Sub(pn, p0));
    const float speed  = lifeMs > 0.f ? path / (lifeMs / 1000.f) : 0.f;
    Info("flight fireball DONE ended=%s samples=%zu life_ms=%.0f path_cm=%.0f chord_cm=%.0f speed_cm_s=%.0f dev_ray_cm=%.0f "
         "dev_ray_2s_cm=%.0f dev_chord_cm=%.0f fall_cm=%.0f end=(%.0f,%.0f,%.0f) straight=%s",
         ended, s.size(), lifeMs, path, chord, speed, devRay, devRay2s, devChord, p0.Z - minZ, pn.X, pn.Y, pn.Z,
         devRay <= kStraightCm ? "YES" : "NO");
}

}  // namespace

void FlightTick(const Spec& sp, bool fired) {
    Flight& f = g_f;
    if (f.finished || !fired) return;
    const auto now = Clock::now();
    if (f.firedAt == Clock::time_point{}) f.firedAt = now;
    if (!f.found) {
        void* const a = FindOne();
        if (!a) {
            if (Past(f.firedAt, kFindBound)) {
                f.finished = true;
                Invalid("shooter", sp, "flight: no fireball_C was seen in the shooter's world after the press");
            }
            return;
        }
        f.found  = true;
        f.seenAt = now;
        f.ref.Set(a);
        f.samples.reserve(kMaxSamples);
        Info("flight fireball seen: sampling its place every tick until it is gone");
    }
    void* const actor = f.ref.Get();
    Vec         at{};
    if (!actor || !E::TryGetActorLocation(actor, at)) return Summarise(sp, "gone");
    const float ms = std::chrono::duration<float, std::milli>(now - f.seenAt).count();
    if (f.samples.size() < kMaxSamples) f.samples.push_back({ms, at});
    if (std::chrono::duration<float, std::milli>(now - f.lastLogAt).count() >= 100.f) {
        f.lastLogAt = now;
        Info("flight fireball t=%.0fms at=(%.0f,%.0f,%.0f)", ms, at.X, at.Y, at.Z);
    }
    if (now - f.seenAt >= kLifeBound) {
        Summarise(sp, "bound");
        Invalid("shooter", sp, "flight: the fireball still lived at the bound (%lld s)", static_cast<long long>(kLifeBound.count()));
    }
}

void FlightReset() { g_f = Flight{}; }

}  // namespace coop::dev::shots_drill::detail
