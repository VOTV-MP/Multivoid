// coop/dev/noise_drill.cpp -- see coop/dev/noise_drill.h.

#include "coop/dev/noise_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_speech.h"
#include "coop/session/rig_verdict.h"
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
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::noise_drill {
namespace {

namespace CF = coop::config;
namespace CR = ::coop::config_registry;
namespace RV = coop::rig_verdict;
namespace V  = coop::voice;

using drill_speech::BuildClip;
using drill_speech::Clip;
using drill_speech::kFrame;
using drill_speech::kNoiseFrames;
using drill_speech::kRate;
using drill_speech::kSettleFrames;
using drill_speech::ReadSpeech;

constexpr const char* kTag = "noise";
constexpr int kFrameMs = 1000 * kFrame / kRate;
constexpr int kOpenFrames = 300 / kFrameMs;           // the first loud frame sent, this far behind the first loud one at most
constexpr int kMissedOneIn = 5;                       // 80 % sent: one loud frame in five may be missed
constexpr float kThresholdDb = -50.f;
constexpr double kQuieterDb = -15.0;                  // n2
constexpr int kCostFrames = 500;
constexpr double kCostBoundMs = 4.0;                  // a fifth of the frame
constexpr uint64_t kSpareMs = 120000;                 // over the clip's own length: the INVALID bound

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
