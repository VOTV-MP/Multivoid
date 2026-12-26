// coop/voice/noise_suppressor.cpp -- see coop/voice/noise_suppressor.h.

#include "coop/voice/noise_suppressor.h"

#include <rnnoise.h>

#include <algorithm>
#include <xmmintrin.h>

namespace coop::voice {
namespace {

constexpr int   kHop = 480;             // the network's frame: 10 ms
constexpr int   kSettleFrames = 12;      // 120 ms: until then the network takes any room for a voice (measured: 40 to 90 ms)
constexpr float kVoiceOpens = 0.35f;    // the probability that opens the gate
constexpr int   kHoldFrames = 30;       // 300 ms: a pause between words does not close it
constexpr float kShut = 0.06f;          // -24 dB: the residue goes down, not to a dead line
constexpr float kOpenStep = 1.0f / 96;  // open in 2 ms, so a word keeps its first consonant
constexpr float kShutStep = 1.0f / 4800;  // shut over 100 ms

// Exact silence (a muted headset) leaves the network's filters on denormal numbers, which are many times slower to compute with: they
// are taken as zero here, and the thread gets its own mode back.
class DenormalsAreZero {
public:
    DenormalsAreZero() : was_(_mm_getcsr()) { _mm_setcsr(was_ | 0x8040); }
    ~DenormalsAreZero() { _mm_setcsr(was_); }
    DenormalsAreZero(const DenormalsAreZero&) = delete;
    DenormalsAreZero& operator=(const DenormalsAreZero&) = delete;

private:
    unsigned was_;
};

}  // namespace

bool NoiseSuppressor::Start(const void* weights, size_t size) {
    Stop();
    if (!weights || size == 0) return false;
    model_ = rnnoise_model_from_buffer(weights, static_cast<int>(size));
    if (model_) state_ = rnnoise_create(model_);
    if (!state_) Stop();
    settleFrames_ = kSettleFrames;
    return state_ != nullptr;
}

void NoiseSuppressor::Stop() {
    if (state_) rnnoise_destroy(state_);
    if (model_) rnnoise_model_free(model_);
    state_ = nullptr;
    model_ = nullptr;
    holdFrames_ = 0;
    gate_ = 0.0f;
}

float NoiseSuppressor::Process(int16_t* samples) {
    if (!state_) return 1.0f;
    const DenormalsAreZero mode;
    float likely = 0.0f;
    for (int at = 0; at < kSamples; at += kHop) {
        float x[kHop];
        for (int i = 0; i < kHop; ++i) x[i] = samples[at + i];   // the network takes 16-bit scale
        float p = rnnoise_process_frame(state_, x, x);
        if (settleFrames_ > 0) {
            --settleFrames_;
            p = 0.0f;
        }
        likely = std::max(likely, p);
        if (p >= kVoiceOpens) holdFrames_ = kHoldFrames;
        else if (holdFrames_ > 0) --holdFrames_;
        const float target = holdFrames_ > 0 ? 1.0f : kShut;
        for (int i = 0; i < kHop; ++i) {
            gate_ = gate_ < target ? std::min(target, gate_ + kOpenStep) : std::max(target, gate_ - kShutStep);
            samples[at + i] = static_cast<int16_t>(std::clamp(x[i] * gate_, -32768.0f, 32767.0f));
        }
    }
    return likely;
}

}  // namespace coop::voice
