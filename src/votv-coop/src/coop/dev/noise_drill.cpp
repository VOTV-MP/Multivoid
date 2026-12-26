// coop/dev/noise_drill.cpp -- see coop/dev/noise_drill.h.

#include "coop/dev/noise_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/noise_suppressor.h"
#include "coop/voice/voice_capture.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace coop::dev::noise_drill {
namespace {

namespace CF = coop::config;
namespace CR = ::coop::config_registry;
namespace RV = coop::rig_verdict;
namespace V  = coop::voice;

constexpr const char* kTag = "noise";
constexpr int kRate = 48000;
constexpr int kFrame = V::NoiseSuppressor::kSamples;  // 20 ms
constexpr int kFrameMs = 1000 * kFrame / kRate;
constexpr int kNoiseFrames = 5 * kRate / kFrame;      // the noise part
constexpr int kSettleFrames = kRate / kFrame;         // the level is judged after its first second
constexpr int kOpenFrames = 300 / kFrameMs;           // the first loud frame sent, this far behind the first loud one at most
constexpr int kMissedOneIn = 5;                       // 80 % sent: one loud frame in five may be missed
constexpr float kNoisePeakDb = -30.f;
constexpr float kClickPeakDb = -12.f;
constexpr size_t kClickSamples = kRate * 5 / 1000;
constexpr size_t kClickEvery = kRate * 400 / 1000;
constexpr uint32_t kSeed = 0x766F6963;
constexpr float kThresholdDb = -50.f;
constexpr double kQuieterDb = -15.0;                  // n2
constexpr double kLoudShare = 0.1;                    // of the loudest frame's RMS: 20 dB under it
constexpr int kCostFrames = 500;
constexpr double kCostBoundMs = 4.0;                  // a fifth of the frame
constexpr uint64_t kSpareMs = 120000;                 // over the clip's own length: the INVALID bound

struct Clip {
    std::vector<int16_t> samples;  // the noise part, then the speech over the same noise
    std::vector<bool> loud;        // for each frame of the speech part, whether the clean speech is loud there
    int loudFrames = 0;
    int firstLoud = -1;            // the clip's frame of the first loud one
    double loudestRms = 0.0;       // of the clean speech's frames
    double noiseRms = 0.0;         // of the clip over the noise part, after its first second
};

struct State {
    std::unique_ptr<V::Capture> capture;
    Clip clip;
    size_t judged = 0;             // frames of the capture's record judged
    size_t frames = 0;             // the clip's
    double outSquares = 0.0;       // the suppressor's output over the noise part, after its first second
    int loudSeen = 0, loudSent = 0;
    int firstSent = -1;            // the clip's frame of the first loud one sent
    unsigned long long audioFrames = 0;   // popped from the capture
    double costMedian = 0.0, costWorst = 0.0, quieterDb = 0.0;
    uint64_t deadlineMs = 0;
    bool done = false;
};
State g;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

double Db(double rms) { return rms > 0.0 ? 20.0 * std::log10(rms / 32768.0) : -120.0; }
float Amplitude(float db) { return 32768.f * std::pow(10.f, db / 20.f); }

double SquaresOf(const int16_t* samples, size_t count) {
    double sum = 0.0;
    for (size_t i = 0; i < count; ++i) sum += static_cast<double>(samples[i]) * samples[i];
    return sum;
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char what[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    if (g.capture) {
        UE_LOGI("[NOISE-DRILL] %zu of %zu frames of the clip judged, %llu audio frames left the capture", g.judged, g.frames,
                g.audioFrames);
        g.capture->Stop();
        g.capture.reset();
    }
    g.done = true;
    RV::Say(kTag, outcome, "%s", what);
}

uint32_t LittleEndian(const std::vector<char>& file, size_t at, int bytes) {
    uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value |= static_cast<uint32_t>(static_cast<uint8_t>(file[at + i])) << (8 * i);
    return value;
}

// The samples of a RIFF WAVE file of 48 kHz mono 16-bit PCM, found by walking its chunks. Empty with `why` set otherwise.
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

// The time of NoiseSuppressor::Process over kCostFrames frames of the clip, on this thread. False when the model did not load.
bool MeasureCost(const std::vector<int16_t>& clip, double& median, double& worst) {
    const void* weights = nullptr;
    size_t bytes = 0;
    V::NoiseSuppressor suppressor;
    if (!V::EmbeddedNoiseModel(weights, bytes) || !suppressor.Start(weights, bytes)) return false;
    std::vector<double> ms;
    ms.reserve(kCostFrames);
    const size_t frames = clip.size() / kFrame;
    int16_t frame[kFrame];
    for (int i = 0; i < kCostFrames; ++i) {
        std::memcpy(frame, clip.data() + (static_cast<size_t>(i) % frames) * kFrame, sizeof(frame));
        const auto from = std::chrono::steady_clock::now();
        suppressor.Process(frame);
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    }
    std::sort(ms.begin(), ms.end());
    median = ms[ms.size() / 2];
    worst = ms.back();
    return true;
}

void Start() {
    const bool red = CF::ResolveEnum(CR::rows::noise_drill_red) == "suppress";
    const std::string path = CF::ResolveString(CR::rows::noise_drill_wav);
    if (path.empty()) return Finish(RV::Outcome::Invalid, "no speech file: noise_drill_wav is empty");
    const char* why = "";
    const std::vector<int16_t> speech = ReadSpeech(path, why);
    if (speech.empty())
        return Finish(RV::Outcome::Invalid, "the speech file %s %s", ue_wrap::log::Text(path).c_str(), why);
    BuildClip(speech, g.clip);
    g.frames = g.clip.samples.size() / kFrame;
    if (g.clip.loudFrames == 0) return Finish(RV::Outcome::Invalid, "the speech file holds only silence");
    UE_LOGI("[NOISE-DRILL] the clip: %d frames of noise at %.1f dBFS RMS, %zu of speech, %d of them loud (the loudest %.1f dBFS "
            "RMS), the first loud one %d ms into the speech",
            kNoiseFrames, Db(g.clip.noiseRms), g.clip.loud.size(), g.clip.loudFrames, Db(g.clip.loudestRms),
            (g.clip.firstLoud - kNoiseFrames) * kFrameMs);
    if (!MeasureCost(g.clip.samples, g.costMedian, g.costWorst))
        return Finish(RV::Outcome::Invalid, "the noise model did not load");
    UE_LOGI("[NOISE-DRILL] n4: one frame of the suppressor over %d frames: median %.3f ms, worst %.3f ms (bound %.1f ms median)",
            kCostFrames, g.costMedian, g.costWorst, kCostBoundMs);
    if (g.costMedian > kCostBoundMs)
        return Finish(RV::Outcome::Fail, "n4: the median frame of the suppressor takes %.3f ms (worst %.3f), over %.1f ms",
                      g.costMedian, g.costWorst, kCostBoundMs);

    V::CaptureConfig config;
    config.activationMode = true;
    config.thresholdDb = kThresholdDb;
    config.noiseSuppression = !red;
    config.testTone = true;
    config.testSamples = std::move(g.clip.samples);
    g.capture = std::make_unique<V::Capture>();
    if (!g.capture->Start(config)) return Finish(RV::Outcome::Invalid, "the capture did not start");
    if (!g.capture->SuppressorRunning()) return Finish(RV::Outcome::Invalid, "the noise model did not load in the capture");
    g.deadlineMs = NowMs() + g.frames * kFrameMs + kSpareMs;
    UE_LOGI("[NOISE-DRILL] playing the clip, noise suppression %s", red ? "off (the red arm)" : "on");
}

// The noise part's frame `i`: n1 at any frame, n2 at the last. False once a verdict is said.
bool JudgeNoise(int i, const V::TestFrame& frame) {
    if (frame.sent) {
        Finish(RV::Outcome::Fail, "n1: frame %d of %d of the noise part was sent, %d ms into it", i, kNoiseFrames, i * kFrameMs);
        return false;
    }
    if (i >= kSettleFrames) g.outSquares += static_cast<double>(frame.outRms) * frame.outRms;
    if (i + 1 < kNoiseFrames) return true;
    UE_LOGI("[NOISE-DRILL] n1: 0 of %d noise frames sent", kNoiseFrames);
    const double out = std::sqrt(g.outSquares / (kNoiseFrames - kSettleFrames));
    g.quieterDb = Db(out) - Db(g.clip.noiseRms);
    UE_LOGI("[NOISE-DRILL] n2: the noise after its first second: in %.1f dBFS, out %.1f dBFS, %.1f dB (bound %.0f dB)",
            Db(g.clip.noiseRms), Db(out), g.quieterDb, kQuieterDb);
    if (g.quieterDb <= kQuieterDb) return true;
    Finish(RV::Outcome::Fail, "n2: the suppressor took the noise down by %.1f dB only (in %.1f dBFS, out %.1f dBFS)",
           -g.quieterDb, Db(g.clip.noiseRms), Db(out));
    return false;
}

// The speech part's frame `i`: n3, FAIL as soon as it cannot hold any more, PASS at the clip's last frame.
void JudgeSpeech(int i, const V::TestFrame& frame) {
    if (g.clip.loud[static_cast<size_t>(i - kNoiseFrames)]) {
        ++g.loudSeen;
        if (frame.sent) {
            ++g.loudSent;
            if (g.firstSent < 0) {
                g.firstSent = i;
                UE_LOGI("[NOISE-DRILL] n3: the first loud frame sent %d ms after the first loud one",
                        (i - g.clip.firstLoud) * kFrameMs);
            }
        }
    }
    if (g.firstSent < 0 && i >= g.clip.firstLoud + kOpenFrames)
        return Finish(RV::Outcome::Fail, "n3: no loud frame sent within %d ms of the first loud one (%d loud frames so far)",
                      kOpenFrames * kFrameMs, g.loudSeen);
    if ((g.loudSeen - g.loudSent) * kMissedOneIn > g.clip.loudFrames)
        return Finish(RV::Outcome::Fail, "n3: %d of the first %d loud frames were not sent, over a fifth of all %d",
                      g.loudSeen - g.loudSent, g.loudSeen, g.clip.loudFrames);
    if (static_cast<size_t>(i) + 1 < g.frames) return;
    const int first = (g.firstSent - g.clip.firstLoud) * kFrameMs;
    UE_LOGI("[NOISE-DRILL] n3: %d of %d loud frames sent (%.0f %%), the first %d ms after the first loud one", g.loudSent,
            g.clip.loudFrames, 100.0 * g.loudSent / g.clip.loudFrames, first);
    Finish(RV::Outcome::Pass, "n1 0 of %d noise frames sent; n2 %.1f dB; n3 %d of %d loud frames sent, the first after %d ms; "
           "n4 median %.3f ms, worst %.3f ms", kNoiseFrames, g.quieterDb, g.loudSent, g.clip.loudFrames, first, g.costMedian,
           g.costWorst);
}

}  // namespace

void Tick() {
    static const bool on = CF::ResolveFlag(CR::rows::noise_drill);
    if (!on || g.done) return;
    if (!g.capture) return Start();
    g.capture->TickTone();
    V::EncodedFrame encoded;
    while (g.capture->PopFrame(encoded))
        if (encoded.len) ++g.audioFrames;
    while (g.judged < g.capture->TestRecord().size()) {
        const V::TestFrame frame = g.capture->TestRecord()[g.judged];
        const int i = static_cast<int>(g.judged++);
        if (i < kNoiseFrames) {
            if (!JudgeNoise(i, frame)) return;
        } else {
            JudgeSpeech(i, frame);
            if (g.done) return;
        }
    }
    if (NowMs() > g.deadlineMs)
        Finish(RV::Outcome::Invalid, "the clip was not fed to its end in time: %zu of %zu frames", g.judged, g.frames);
}

}  // namespace coop::dev::noise_drill
