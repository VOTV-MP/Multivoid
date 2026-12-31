// coop/dev/drill_speech.h -- [dev] the speech the microphone's drills play: the reader of the speech file, and the clip the noise
// drill builds from it (a noise part, then the speech over the same noise).

#pragma once

#include "coop/voice/noise_suppressor.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::drill_speech {

inline constexpr int kRate = 48000;
inline constexpr int kFrame = coop::voice::NoiseSuppressor::kSamples;  // 20 ms

// The clip's shape, which the noise drill judges by.
inline constexpr int kNoiseFrames = 5 * kRate / kFrame;      // the noise part
inline constexpr int kSettleFrames = kRate / kFrame;         // the level is judged after its first second

struct Clip {
    std::vector<int16_t> samples;  // the noise part, then the speech over the same noise
    std::vector<bool> loud;        // for each frame of the speech part, whether the clean speech is loud there
    int loudFrames = 0;
    int firstLoud = -1;            // the clip's frame of the first loud one
    double loudestRms = 0.0;       // of the clean speech's frames
    double noiseRms = 0.0;         // of the clip over the noise part, after its first second
};

// The samples of a RIFF WAVE file of 48 kHz mono 16-bit PCM, found by walking its chunks. Empty with `why` set otherwise.
std::vector<int16_t> ReadSpeech(const std::string& path, const char*& why);

void BuildClip(const std::vector<int16_t>& speech, Clip& clip);

}  // namespace coop::dev::drill_speech
