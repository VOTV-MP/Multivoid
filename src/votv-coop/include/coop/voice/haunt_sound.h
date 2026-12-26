// coop/voice/haunt_sound.h -- what the radio hauntings that are nobody's voice are made of (coop/voice/radio_haunt), worked out sample
// by sample: a crackle with a buzz in it, a murmur with a voice's shape and no words, and the bare static of an open channel. Each
// goes through the radio's own sound after (coop/voice/radio_fx). 48 kHz mono. Pure.

#pragma once

#include <cstdint>

namespace coop::voice {

enum class HauntSound : uint8_t { Crackle, Murmur, Static };

class HauntVoice {
public:
    void Start(HauntSound what, uint32_t seed);
    // The next `count` samples; false when the sound had ended before them.
    bool Fill(int16_t* out, int count);
    float Seconds() const { return static_cast<float>(length_) / 48000.f; }

private:
    float Unit();
    float Crackle(float t);
    float Murmur();

    struct Syllable { int from = 0, len = 0; float pitch = 0, f1 = 0, f2 = 0, f1To = 0, f2To = 0; };
    struct Peak { float y1 = 0, y2 = 0; float Run(float x, float hz, float width); };

    HauntSound what_ = HauntSound::Static;
    uint32_t rng_ = 1;
    int at_ = 0, length_ = 0;
    float click_ = 0, clickFall_ = 0, buzz_ = 0, low_ = 0;
    Syllable syl_[8];
    int syllables_ = 0;
    float phase_ = 0, jitter_ = 0;
    Peak p1_, p2_, p3_;
};

bool RunHauntSoundSelftest();

}  // namespace coop::voice
