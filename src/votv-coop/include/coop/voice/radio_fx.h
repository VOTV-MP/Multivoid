// coop/voice/radio_fx.h -- the radio's sound, made at the listener: a voice that comes over the radio is played as a
// small speaker on a narrow broadcast would play it. In order, per sample:
//   - a band-pass (two high-passes at 350 Hz, two low-passes at 3.2 kHz): the lows and highs cut away;
//   - heavy compression (fast attack, 6:1 over -24 dB, made back up) and a light tanh saturation: an overloaded mic,
//     its loud and quiet words evened out, then the band's top cut again;
//   - a slight pitch warble (a 4 Hz wobble of a short delay);
//   - static behind it: pink noise and a rare crackle, opened by a gate on the voice, so it falls away in a silence;
//   - a short static burst as a transmission starts and, now and then, a signal drop: the voice cut for 40 to 120 ms
//     under a louder burst;
//   - the way's loss (coop/voice/radio_signal), 0 at the radio tower to 1 at the map's fence: the static grows with it, the
//     drops come oftener and last longer, the voice sinks and sways, and at 1 there is the static and no voice.
// A proximity voice never passes here: only a voice whose frames came over the radio is run through it. Pure arithmetic,
// no engine and no allocation; one state per playing voice, owned by whoever plays it: the mixer's audio callback
// (coop/voice/voice_playback), or the engine voice on the game thread (coop/voice/voice_engine_play), about 960 samples
// per 20 ms frame per radio speaker `[I]`.

#pragma once

#include <cstdint>

namespace coop::voice {

// The static's level under a radio voice, before the caller's own gain: about -30 dB.
constexpr float kRadioStatic = 0.03f;

class RadioFx {
public:
    // A transmission starts (the channel came back after silence): every filter and envelope from rest, and the key-up
    // burst armed. `loss` is the way's now.
    void Start(uint32_t seed, float loss);
    // The way's loss from here on; the sound glides to it, so a step of the reader's is not heard.
    void SetLoss(float loss);

    // One sample of the voice in, as heard over the radio out; `noise` gets the static to lay under it, before any
    // level of the caller's.
    float Process(float voice, float& noise);

private:
    struct Biquad {
        float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f;
        float z1 = 0.f, z2 = 0.f;
        float Run(float x) {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    float White();
    void Weather();   // what the loss now does to the voice, the static and the drops

    Biquad hp1_, hp2_, lp1_, lp2_, lpPost_, noiseLp_;
    float compEnv_ = 0.f, gateEnv_ = 0.f, gate_ = 0.f;
    float pink_[3] = {};
    static constexpr int kDelay = 512;
    float delay_[kDelay] = {};
    int write_ = 0;
    float phase_ = 0.f;
    uint32_t rng_ = 0x2545F491u;
    int burst_ = 0;      // samples of static burst left
    int drop_ = 0;       // samples of signal drop left
    float dropGain_ = 1.f;
    float loss_ = 0.f, lossTo_ = 0.f;
    float sway_ = 0.f, sway2_ = 0.f;        // phases of the slow fade
    int   weatherIn_ = 0;                    // samples until Weather looks again
    float voiceGain_ = 1.f, static_ = 1.f, floor_ = 0.1f;
    uint32_t dropOdds_ = 1u;
    uint32_t crackleMask_ = 0xFFFu;          // a crackle about once in so many samples and one
};

}  // namespace coop::voice
