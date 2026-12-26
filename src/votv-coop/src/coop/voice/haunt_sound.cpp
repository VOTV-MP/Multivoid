// coop/voice/haunt_sound.cpp -- see coop/voice/haunt_sound.h.

#include "coop/voice/haunt_sound.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cmath>

namespace coop::voice {
namespace {

constexpr float kRate = 48000.f;
constexpr float kPi = 3.14159265f;
constexpr float kBuzzHz = 217.f;   // what a radio near a strong transmitter picks up

float Smooth(float t) {
    t = (std::min)((std::max)(t, 0.f), 1.f);
    return t * t * (3.f - 2.f * t);
}

}  // namespace

float HauntVoice::Unit() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ >> 8) / 16777216.f;
}

float HauntVoice::Peak::Run(float x, float hz, float width) {
    const float r = std::exp(-kPi * width / kRate);
    const float y = (1.f - r) * x + 2.f * r * std::cos(2.f * kPi * hz / kRate) * y1 - r * r * y2;
    y2 = y1;
    y1 = y;
    return y;
}

void HauntVoice::Start(HauntSound what, uint32_t seed) {
    *this = HauntVoice{};
    what_ = what;
    rng_ = seed | 1u;
    for (int i = 0; i < 8; ++i) Unit();
    if (what == HauntSound::Static) {
        length_ = static_cast<int>((12.f + 6.f * Unit()) * kRate);
        return;
    }
    if (what == HauntSound::Crackle) {
        length_ = static_cast<int>((6.f + 3.f * Unit()) * kRate);
        return;
    }
    // Four to seven syllables under a falling pitch. Each slides from one vowel to another.
    syllables_ = 4 + static_cast<int>(Unit() * 4.f);
    int at = static_cast<int>(0.15f * kRate);
    const float base = 84.f + 16.f * Unit();
    for (int i = 0; i < syllables_; ++i) {
        Syllable& s = syl_[i];
        s.from = at;
        s.len = static_cast<int>((0.16f + 0.2f * Unit()) * kRate);
        s.pitch = base * (1.12f - 0.05f * static_cast<float>(i) + 0.08f * Unit());
        s.f1 = 300.f + 420.f * Unit();
        s.f1To = 300.f + 420.f * Unit();
        s.f2 = 850.f + 1000.f * Unit();
        s.f2To = 850.f + 1000.f * Unit();
        at += s.len + static_cast<int>((Unit() < 0.25f ? 0.22f : 0.03f) * kRate);
    }
    length_ = at + static_cast<int>(0.25f * kRate);
}

float HauntVoice::Crackle(float t) {
    // It swells and goes. A click now and then, thick at the height; the buzz in short groups.
    const float total = Seconds();
    const float swell = Smooth(t / 1.6f) * Smooth((total - t) / 1.2f);
    if (Unit() < (12.f + 90.f * swell) / kRate) {
        click_ = (0.35f + 0.65f * Unit()) * (Unit() < 0.5f ? -1.f : 1.f);
        clickFall_ = std::exp(-1.f / ((0.0004f + 0.003f * Unit()) * kRate));
    }
    click_ *= clickFall_;
    const float group = std::fmod(t, 0.62f);
    const bool on = group < 0.34f && std::fmod(group, 0.115f) < 0.07f;
    buzz_ += 0.01f * ((on ? 1.f : 0.f) - buzz_);
    const float saw = 2.f * std::fmod(t * kBuzzHz, 1.f) - 1.f;
    return 0.75f * swell * (click_ + 0.3f * click_ * (Unit() * 2.f - 1.f)) + 0.16f * swell * buzz_ * saw;
}

float HauntVoice::Murmur() {
    const Syllable* s = nullptr;
    for (int i = 0; i < syllables_ && !s; ++i)
        if (at_ >= syl_[i].from && at_ < syl_[i].from + syl_[i].len) s = &syl_[i];
    float level = 0.f, f1 = 500.f, f2 = 1300.f, pitch = 90.f;
    if (s) {
        const float t = static_cast<float>(at_ - s->from) / static_cast<float>(s->len);
        // A slow rise and a quick end: a syllable the wrong way round.
        level = Smooth(t / 0.7f) * Smooth((1.f - t) / 0.12f);
        f1 = s->f1 + (s->f1To - s->f1) * t;
        f2 = s->f2 + (s->f2To - s->f2) * t;
        pitch = s->pitch * (1.f - 0.06f * t);
    }
    jitter_ += 0.002f * ((Unit() * 2.f - 1.f) - jitter_);
    phase_ += pitch * (1.f + 2.5f * jitter_) / kRate;
    if (phase_ >= 1.f) phase_ -= 1.f;
    // The throat: a pulse that opens and snaps shut, and breath.
    const float pulse = phase_ < 0.6f ? phase_ / 0.6f : (phase_ < 0.68f ? -2.5f * (phase_ - 0.6f) / 0.08f : 0.f);
    const float source = level * (pulse + 0.18f * (Unit() * 2.f - 1.f));
    const float y = 9.f * p1_.Run(source, f1, 90.f) + 6.5f * p2_.Run(source, f2, 130.f) + 3.f * p3_.Run(source, 2550.f, 200.f);
    return std::tanh(1.3f * y) * 0.55f;
}

bool HauntVoice::Fill(int16_t* out, int count) {
    if (at_ >= length_) return false;
    for (int i = 0; i < count; ++i) {
        float y = 0.f;
        if (at_ < length_) {
            const float t = static_cast<float>(at_) / kRate;
            switch (what_) {
            case HauntSound::Crackle: y = Crackle(t); break;
            case HauntSound::Murmur:  y = Murmur(); break;
            case HauntSound::Static:
                // Next to nothing of its own: enough to hold the radio's static open.
                low_ += 0.08f * ((Unit() * 2.f - 1.f) - low_);
                y = 0.35f * low_ * (0.25f + 0.75f * Smooth(t / 3.f));
                break;
            }
            // What keeps the channel open between two clicks or two syllables.
            if (what_ != HauntSound::Static) y += 0.03f * (Unit() * 2.f - 1.f);
        }
        ++at_;
        out[i] = static_cast<int16_t>((std::min)((std::max)(y, -1.f), 1.f) * 30000.f);
    }
    return true;
}

bool RunHauntSoundSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++pass;
        else UE_LOGE("haunt_sound selftest FAIL: %s", what);
    };
    for (HauntSound what : {HauntSound::Crackle, HauntSound::Murmur, HauntSound::Static}) {
        bool lasts = true, loud = true, clean = true, never = true;
        for (uint32_t seed = 1; seed < 40; ++seed) {
            HauntVoice v;
            v.Start(what, seed * 2654435761u);
            const float s = v.Seconds();
            lasts = lasts && (what == HauntSound::Murmur ? s > 0.9f && s < 4.5f : s >= 6.f && s <= 18.f);
            int16_t pcm[960];
            double sum = 0;
            int n = 0, flat = 0, gaps = 0;
            while (v.Fill(pcm, 960)) {
                double part = 0;
                for (int16_t x : pcm) {
                    part += static_cast<double>(x) * x;
                    flat += x >= 30000 || x <= -30000;
                }
                sum += part;
                n += 960;
                gaps += part / 960 < 104.0 * 104.0;   // the level under which a voice's spurt is closed
            }
            const double rms = std::sqrt(sum / n) / 32768.0;
            loud = loud && rms > (what == HauntSound::Static ? 0.01 : 0.02) && rms < 0.4;
            clean = clean && flat < n / 100;
            never = never && gaps <= 15;
        }
        check(lasts, "it lasts as long as it should");
        check(loud, "it is heard and does not deafen");
        check(clean, "it does not hit the ceiling");
        check(never, "nothing in it is silent enough to close the channel");
    }
    UE_LOGI("haunt_sound selftest: %s (%d/%d)", pass == total ? "ALL PASS" : "FAIL", pass, total);
    return pass == total;
}

}  // namespace coop::voice
