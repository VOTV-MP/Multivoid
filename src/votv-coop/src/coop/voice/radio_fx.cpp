// coop/voice/radio_fx.cpp -- see coop/voice/radio_fx.h.

#include "coop/voice/radio_fx.h"

#include <cmath>

namespace coop::voice {
namespace {

constexpr float kRate = 48000.f;
constexpr float kPi = 3.14159265f;

// The audio EQ cookbook's second-order high- and low-pass, Q 0.707.
void Pass(float hz, bool high, float& b0, float& b1, float& b2, float& a1, float& a2) {
    const float w = 2.f * kPi * hz / kRate;
    const float cw = std::cos(w), alpha = std::sin(w) / (2.f * 0.7071f);
    const float a0 = 1.f + alpha;
    const float k = high ? (1.f + cw) * 0.5f : (1.f - cw) * 0.5f;
    b0 = k / a0;
    b1 = (high ? -(1.f + cw) : (1.f - cw)) / a0;
    b2 = k / a0;
    a1 = -2.f * cw / a0;
    a2 = (1.f - alpha) / a0;
}

// Envelope steps for a time constant in seconds, worked out once.
float Coef(float seconds) { return 1.f - std::exp(-1.f / (seconds * kRate)); }
struct Steps {
    float compAttack = Coef(0.003f), compRelease = Coef(0.08f);
    float envAttack = Coef(0.002f), envRelease = Coef(0.12f);
    float gateOpen = Coef(0.004f), gateClose = Coef(0.15f);
};
const Steps& K() {
    static const Steps k;
    return k;
}

constexpr float kCompThreshold = 0.063f;   // -24 dBFS
constexpr float kCompRatio = 6.f;
constexpr float kMakeup = 2.6f;
constexpr float kDrive = 1.8f;
const float kInvTanhDrive = 1.f / std::tanh(kDrive);   // worked out once: the saturation's make-up
constexpr float kGateOpen = 0.012f;        // about -38 dBFS of band-passed voice opens the static's gate
constexpr float kWarbleHz = 4.f;
constexpr float kWarbleBase = 96.f;        // samples of delay, 2 ms
constexpr float kWarbleDepth = 10.f;       // samples either side: a slight wobble of pitch
constexpr float kDropEveryS = 3.f;         // a drop starts about once in three seconds of voice by the tower
constexpr float kDropEveryFarS = 0.3f;     // and about three times a second at the fence
constexpr int kWeatherSamples = 64;
constexpr float kLossGlideS = 0.25f;
constexpr float kFadeFrom = 0.3f;          // the loss up to which the voice keeps its level
constexpr float kStaticNear = 3.f;         // the static by the tower and at the fence, times kRadioStatic
constexpr float kStaticFar = 8.5f;
constexpr float kSwayHz = 0.37f, kSway2Hz = 0.93f;
constexpr float kSway = 0.18f;             // the slow fade's depth halfway out, in loss
constexpr int kKeyUpBurst = 3360;          // 70 ms

}  // namespace

float RadioFx::White() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(static_cast<int32_t>(rng_)) / 2147483648.f;
}

void RadioFx::SetLoss(float loss) { lossTo_ = std::fmin(std::fmax(loss, 0.f), 1.f); }

void RadioFx::Weather() {
    const float step = static_cast<float>(kWeatherSamples) / kRate;
    loss_ += (1.f - std::exp(-step / kLossGlideS)) * (lossTo_ - loss_);
    sway_ = std::fmod(sway_ + kSwayHz * step, 1.f);
    sway2_ = std::fmod(sway2_ + kSway2Hz * step, 1.f);
    // Nothing sways by the tower or past the fence.
    const float wave = 0.6f * std::sin(2.f * kPi * sway_) + 0.4f * std::sin(2.f * kPi * sway2_);
    const float loss = std::fmin(std::fmax(loss_ + kSway * 4.f * loss_ * (1.f - loss_) * wave, 0.f), 1.f);
    const float t = std::fmin(std::fmax((loss - kFadeFrom) / (1.f - kFadeFrom), 0.f), 1.f);
    voiceGain_ = 1.f - t * t;
    static_ = kStaticNear + (kStaticFar - kStaticNear) * loss;
    floor_ = 0.15f + 0.55f * loss;
    crackleMask_ = loss > 0.7f ? 0x3FFu : loss > 0.35f ? 0x7FFu : 0xFFFu;
    dropOdds_ = static_cast<uint32_t>((kDropEveryS + (kDropEveryFarS - kDropEveryS) * loss) * kRate);
}

void RadioFx::Start(uint32_t seed, float loss) {
    *this = RadioFx{};
    rng_ = seed | 1u;
    SetLoss(loss);
    loss_ = lossTo_;
    sway_ = static_cast<float>(seed & 0xFFu) / 256.f;
    sway2_ = static_cast<float>((seed >> 8) & 0xFFu) / 256.f;
    Pass(350.f, true, hp1_.b0, hp1_.b1, hp1_.b2, hp1_.a1, hp1_.a2);
    hp2_ = hp1_;
    Pass(3200.f, false, lp1_.b0, lp1_.b1, lp1_.b2, lp1_.a1, lp1_.a2);
    lp2_ = lp1_;
    Pass(3400.f, false, lpPost_.b0, lpPost_.b1, lpPost_.b2, lpPost_.a1, lpPost_.a2);
    Pass(4000.f, false, noiseLp_.b0, noiseLp_.b1, noiseLp_.b2, noiseLp_.a1, noiseLp_.a2);
    burst_ = kKeyUpBurst;
}

float RadioFx::Process(float voice, float& noise) {
    // The band: two poles of each, so the cut is steep.
    float x = lp2_.Run(lp1_.Run(hp2_.Run(hp1_.Run(voice))));
    const float level = std::fabs(x);
    if (weatherIn_-- <= 0) {
        Weather();
        weatherIn_ = kWeatherSamples - 1;
    }

    // Compression: a fast attack, a slower release, everything over the threshold pressed 6 to 1, made back up.
    const Steps& k = K();
    compEnv_ += (level > compEnv_ ? k.compAttack : k.compRelease) * (level - compEnv_);
    float gain = 1.f;
    if (compEnv_ > kCompThreshold) gain = (kCompThreshold + (compEnv_ - kCompThreshold) / kCompRatio) / compEnv_;
    x *= gain * kMakeup;
    // Saturation: a soft clip of the pressed signal, then the band's top cut again.
    x = lpPost_.Run(std::tanh(kDrive * x) * kInvTanhDrive);

    // The warble: a short delay whose length wobbles, read between its samples.
    delay_[write_] = x;
    phase_ += kWarbleHz / kRate;
    if (phase_ >= 1.f) phase_ -= 1.f;
    const float d = kWarbleBase + kWarbleDepth * std::sin(2.f * kPi * phase_);
    float at = static_cast<float>(write_) - d;
    if (at < 0.f) at += kDelay;
    const int i0 = static_cast<int>(at);
    const int i1 = (i0 + 1) % kDelay;
    const float f = at - static_cast<float>(i0);
    float y = delay_[i0] * (1.f - f) + delay_[i1] * f;
    write_ = (write_ + 1) % kDelay;

    // The static's gate: opened by the voice, closed in a silence.
    gateEnv_ += (level > gateEnv_ ? k.envAttack : k.envRelease) * (level - gateEnv_);
    const float target = gateEnv_ > kGateOpen ? 1.f : 0.f;
    gate_ += (target > gate_ ? k.gateOpen : k.gateClose) * (target - gate_);

    // Pink noise (three poles of the economy filter) through the band's top, and a rare crackle.
    const float w = White();
    pink_[0] = 0.99765f * pink_[0] + w * 0.0990f;
    pink_[1] = 0.96300f * pink_[1] + w * 0.2965f;
    pink_[2] = 0.57000f * pink_[2] + w * 1.0526f;
    float n = noiseLp_.Run((pink_[0] + pink_[1] + pink_[2] + w * 0.1848f) * 0.25f);
    if ((rng_ & crackleMask_) == 0u) n += (rng_ & 0x1000u) ? 0.7f : -0.7f;

    // A drop: now and then, while the voice is on, the signal cuts out under a burst.
    if (drop_ == 0 && gate_ > 0.5f && (rng_ % dropOdds_) == 0u)
        drop_ = static_cast<int>(static_cast<float>(1920u + rng_ % 3840u) * (1.f + 1.5f * loss_));
    float burst = 0.f;
    if (drop_ > 0) {
        --drop_;
        dropGain_ += 0.02f * (0.f - dropGain_);
        burst = 1.f;
    } else {
        dropGain_ += 0.02f * (1.f - dropGain_);
    }
    if (burst_ > 0) {
        --burst_;
        burst = 1.f;
    }
    y *= dropGain_ * voiceGain_;

    // A burst stands over the static of its place.
    noise = n * (burst > 0.f ? std::fmax(3.f, 1.3f * static_) : static_ * (floor_ + (1.f - floor_) * gate_));
    return y;
}

}  // namespace coop::voice
