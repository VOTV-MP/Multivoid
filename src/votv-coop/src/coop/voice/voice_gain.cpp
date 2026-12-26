// coop/voice/voice_gain.cpp -- see coop/voice/voice_gain.h.

#include "coop/voice/voice_gain.h"

#include <algorithm>
#include <cmath>

namespace coop::voice {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kRateHz = 48000.0f;
constexpr float kFarEarShare = 0.35f;   // what the far ear keeps of a voice straight to one side
constexpr float kOpenHz = 18000.0f;     // a cutoff here takes nothing a voice has
constexpr float kOneWallHz = 900.0f;
constexpr float kManyWallsHz = 350.0f;
constexpr float kOneWallDb = -8.0f;     // the low-pass takes its own share on top
constexpr float kManyWallsDb = -20.0f;
constexpr int   kGlideBlock = 48;       // the cutoff moves once a millisecond
constexpr float kGlide = 0.05f;         // and closes a twentieth of the way, about 20 ms

// `clear` at 0, `one` at 1, `many` at 2, straight between.
float Along(float obstruction, float clear, float one, float many) {
    const float o = std::clamp(obstruction, 0.0f, 2.0f);
    return o <= 1.0f ? clear + (one - clear) * o : one + (many - one) * (o - 1.0f);
}

}  // namespace

float DistanceGain(float dist, float dz, float rangeCm, bool whispering, bool walls) {
    if (!HasReach(rangeCm, whispering)) return 1.0f;
    const float base = rangeCm > 0.0f ? rangeCm : DefaultRangeCm();
    const float maxDist = whispering ? base * 0.5f : base;
    const float att = std::clamp(1.0f - dist / maxDist, 0.0f, 1.0f);
    if (walls) return att;
    const float vfade = std::max(0.0f, 1.0f - std::fabs(dz) / (base * kVerticalFadeRatio));
    return att * vfade;
}

float NearFieldMakeup(float dist) {
    if (dist >= kNearFieldCm) return 1.0f;
    constexpr float kAhead = 0.70710678f, kNoSide = 0.5f;   // an ear's share: a source straight ahead, and one with no side at all
    const float inside = 1.0f - (dist / kNearFieldCm) * (dist / kNearFieldCm);
    return kAhead / (kAhead + (kNoSide - kAhead) * inside);
}

void PanGains(float dx, float dy, float dz, float yawRad, float& left, float& right) {
    const float side = -dx * std::sin(yawRad) + dy * std::cos(yawRad);
    // Over the whole distance, not the level part of it: a speaker overhead or underfoot is in the middle.
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    float pan = dist > 1.0f ? side / dist : 0.0f;
    pan *= std::min(1.0f, dist / kNearFieldCm);
    left = 1.0f - std::max(0.0f, pan) * (1.0f - kFarEarShare);
    right = 1.0f - std::max(0.0f, -pan) * (1.0f - kFarEarShare);
}

float WallGain(float obstruction) {
    return std::pow(10.0f, Along(obstruction, 0.0f, kOneWallDb, kManyWallsDb) / 20.0f);
}

float WallCutoffHz(float obstruction) {
    return std::exp(Along(obstruction, std::log(kOpenHz), std::log(kOneWallHz), std::log(kManyWallsHz)));
}

void WallFilter::Reset() { cutoff_ = ic1_ = ic2_ = 0.0f; }

void WallFilter::Process(float* samples, int count, float cutoffHz) {
    if (cutoff_ <= 0.0f) cutoff_ = cutoffHz;
    constexpr float kPassHz = kOpenHz * 0.98f;
    if (cutoff_ >= kPassHz && cutoffHz >= kPassHz) return;   // open air: the samples as they came
    // A state-variable filter with trapezoidal integrators (Zavalishin's), Butterworth: it stays stable while its cutoff moves.
    constexpr float k = 1.41421356f;
    for (int at = 0; at < count; at += kGlideBlock) {
        cutoff_ += (cutoffHz - cutoff_) * kGlide;
        const float g = std::tan(kPi * std::clamp(cutoff_, 20.0f, kOpenHz) / kRateHz);
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        const int end = std::min(count, at + kGlideBlock);
        for (int i = at; i < end; ++i) {
            const float v3 = samples[i] - ic2_;
            const float v1 = a1 * ic1_ + a2 * v3;
            const float v2 = ic2_ + a2 * ic1_ + a3 * v3;
            ic1_ = 2.0f * v1 - ic1_;
            ic2_ = 2.0f * v2 - ic2_;
            samples[i] = v2;
        }
    }
}

}  // namespace coop::voice
