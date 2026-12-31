// coop/dev/drill_speech.cpp -- see coop/dev/drill_speech.h.

#include "coop/dev/drill_speech.h"

#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

namespace coop::dev::drill_speech {
namespace {

constexpr float kNoisePeakDb = -30.f;
constexpr float kClickPeakDb = -12.f;
constexpr size_t kClickSamples = kRate * 5 / 1000;
constexpr size_t kClickEvery = kRate * 400 / 1000;
constexpr uint32_t kSeed = 0x766F6963;
constexpr double kLoudShare = 0.1;                    // of the loudest frame's RMS: 20 dB under it

float Amplitude(float db) { return 32768.f * std::pow(10.f, db / 20.f); }

double SquaresOf(const int16_t* samples, size_t count) {
    double sum = 0.0;
    for (size_t i = 0; i < count; ++i) sum += static_cast<double>(samples[i]) * samples[i];
    return sum;
}

uint32_t LittleEndian(const std::vector<char>& file, size_t at, int bytes) {
    uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value |= static_cast<uint32_t>(static_cast<uint8_t>(file[at + i])) << (8 * i);
    return value;
}

}  // namespace

std::vector<int16_t> ReadSpeech(const std::string& path, const char*& why) {
    std::ifstream in(std::filesystem::path(coop::text::FromUtf8Lossy(path.c_str())), std::ios::binary);
    if (!in) {
        why = "does not open";
        return {};
    }
    const std::vector<char> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto is = [&file](size_t at, const char* id) { return std::memcmp(file.data() + at, id, 4) == 0; };
    if (file.size() < 12 || !is(0, "RIFF") || !is(8, "WAVE")) {
        why = "is no RIFF WAVE file";
        return {};
    }
    bool format = false;
    size_t dataAt = 0, dataBytes = 0;
    for (size_t at = 12; at + 8 <= file.size();) {
        const size_t length = LittleEndian(file, at + 4, 4), body = at + 8;
        const size_t have = std::min(length, file.size() - body);
        if (is(at, "fmt ") && have >= 16) {
            const uint32_t tag = LittleEndian(file, body, 2);
            format = (tag == 1 || tag == 0xFFFE) && LittleEndian(file, body + 2, 2) == 1 &&
                     LittleEndian(file, body + 4, 4) == kRate && LittleEndian(file, body + 14, 2) == 16;
        } else if (is(at, "data")) {
            dataAt = body;
            dataBytes = have;
        }
        at = body + length + (length & 1);
    }
    if (!format || dataBytes < 2) {
        why = "is not 48 kHz mono 16-bit PCM with a data chunk";
        return {};
    }
    std::vector<int16_t> samples(dataBytes / 2);
    std::memcpy(samples.data(), file.data() + dataAt, samples.size() * 2);
    return samples;
}

void BuildClip(const std::vector<int16_t>& speech, Clip& clip) {
    const size_t speechFrames = (speech.size() + kFrame - 1) / kFrame;
    const size_t noiseSamples = static_cast<size_t>(kNoiseFrames) * kFrame;
    const size_t total = noiseSamples + speechFrames * kFrame;
    std::mt19937 rng(kSeed);
    const auto white = [&rng] { return static_cast<float>(rng()) / 2147483648.f - 1.f; };
    // Pink noise: white through Paul Kellet's three-pole filter, scaled so that the noise part peaks where it should.
    std::vector<float> mix(total);
    float b0 = 0.f, b1 = 0.f, b2 = 0.f, peak = 0.f;
    for (size_t i = 0; i < total; ++i) {
        const float w = white();
        b0 = 0.99765f * b0 + w * 0.0990460f;
        b1 = 0.96300f * b1 + w * 0.2965164f;
        b2 = 0.57000f * b2 + w * 1.0526913f;
        mix[i] = b0 + b1 + b2 + w * 0.1848f;
        if (i < noiseSamples) peak = std::max(peak, std::fabs(mix[i]));
    }
    const float scale = Amplitude(kNoisePeakDb) / peak;
    for (float& s : mix) s *= scale;
    for (size_t at = kClickEvery; at + kClickSamples <= total; at += kClickEvery) {
        float burst[kClickSamples];
        float top = 0.f;
        for (float& s : burst) {
            s = white();
            top = std::max(top, std::fabs(s));
        }
        for (size_t i = 0; i < kClickSamples; ++i) mix[at + i] += burst[i] * Amplitude(kClickPeakDb) / top;
    }
    for (size_t i = 0; i < speech.size(); ++i) mix[noiseSamples + i] += static_cast<float>(speech[i]);
    clip.samples.resize(total);
    for (size_t i = 0; i < total; ++i) clip.samples[i] = static_cast<int16_t>(std::clamp(mix[i], -32768.f, 32767.f));

    const size_t settled = static_cast<size_t>(kSettleFrames) * kFrame;
    clip.noiseRms = std::sqrt(SquaresOf(clip.samples.data() + settled, noiseSamples - settled) /
                              static_cast<double>(noiseSamples - settled));
    std::vector<double> rms(speechFrames);
    for (size_t k = 0; k < speechFrames; ++k) {
        const size_t at = k * kFrame;
        rms[k] = std::sqrt(SquaresOf(speech.data() + at, std::min<size_t>(kFrame, speech.size() - at)) / kFrame);
        clip.loudestRms = std::max(clip.loudestRms, rms[k]);
    }
    clip.loud.resize(speechFrames);
    for (size_t k = 0; k < speechFrames; ++k) {
        clip.loud[k] = clip.loudestRms > 0.0 && rms[k] >= kLoudShare * clip.loudestRms;
        if (!clip.loud[k]) continue;
        ++clip.loudFrames;
        if (clip.firstLoud < 0) clip.firstLoud = kNoiseFrames + static_cast<int>(k);
    }
}

}  // namespace coop::dev::drill_speech
