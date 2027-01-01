// coop/voice/voice_capture.cpp -- see coop/voice/voice_capture.h.

#include "coop/voice/voice_capture.h"

#include "coop/input/input_owner.h"  // IsForeground, OverlayOwnsText -- the cross-process PTT gate
#include "coop/voice/voice_keys.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cmath>
#include <cstring>

#include <miniaudio.h>
#include <opus.h>

namespace coop::voice {

namespace {

constexpr int kSampleRate = 48000;
constexpr int kFrameSamples = 960;            // 20 ms
constexpr int kPttReleaseFrames = 5;          // ~100 ms (SVC)
constexpr int kVoiceDeactivationFrames = 25;  // ~500 ms (SVC)
constexpr float kLowestDb = -127.0f;
constexpr float kVoiceLikely = 0.5f;          // the suppressor's voice probability that may open the open mic
constexpr size_t kSourceRecord = 30000;       // [dev] how many frames of a testSource are recorded
static_assert(NoiseSuppressor::kSamples == kFrameSamples);
static_assert(EchoCanceller::kSamples == kFrameSamples);

float PeakDb(const int16_t* s, int n) {
    int peak = 0;
    for (int i = 0; i < n; ++i) {
        const int a = s[i] < 0 ? -s[i] : s[i];
        if (a > peak) peak = a;
    }
    if (peak <= 0) return kLowestDb;
    return 20.0f * std::log10(static_cast<float>(peak) / 32768.0f);
}

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

// miniaudio C-style callback (pUserData = the Capture*). The friend keeps a
// plain void* signature so the header stays miniaudio-free; the properly-typed
// trampoline below is what miniaudio actually calls.
void CaptureDataCallback(void* dev, void* /*out*/, const void* in, unsigned int frameCount) {
    auto* device = static_cast<ma_device*>(dev);
    auto* self = static_cast<Capture*>(device->pUserData);
    if (!self || !in) return;
    const int16_t* samples = static_cast<const int16_t*>(in);
    unsigned int remaining = frameCount;
    while (remaining > 0) {
        const unsigned int take =
            remaining < static_cast<unsigned int>(kFrameSamples - self->stagingFill_)
                ? remaining
                : static_cast<unsigned int>(kFrameSamples - self->stagingFill_);
        std::memcpy(self->staging_ + self->stagingFill_, samples, take * sizeof(int16_t));
        self->stagingFill_ += static_cast<int>(take);
        samples += take;
        remaining -= take;
        if (self->stagingFill_ == kFrameSamples) {
            self->stagingFill_ = 0;
            self->ProcessFrame(self->staging_);
        }
    }
}

bool Capture::Start(const CaptureConfig& cfg) {
    if (running_) return true;
    cfg_ = cfg;
    gainDb_.store(cfg.gainDb, std::memory_order_relaxed);
    thresholdDb_.store(cfg.thresholdDb, std::memory_order_relaxed);
    toneMode_ = cfg.testTone;

    int err = 0;
    OpusEncoder* enc = opus_encoder_create(kSampleRate, 1, OPUS_APPLICATION_VOIP, &err);
    if (!enc || err != OPUS_OK) {
        UE_LOGW("voice_capture: opus_encoder_create failed (%d)", err);
        return false;
    }
    // The SVC encoder shape: FEC vs 5% expected loss; bitrate capped so a
    // frame always fits kVoiceMaxOpusBytes (48 kbps * 20 ms = 120 B typical).
    opus_encoder_ctl(enc, OPUS_SET_BITRATE(48000));
    opus_encoder_ctl(enc, OPUS_SET_INBAND_FEC(1));
    opus_encoder_ctl(enc, OPUS_SET_PACKET_LOSS_PERC(5));
    encoder_ = enc;

    if (toneMode_) {
        toneLastMs_ = NowMs();
        toneCarryMs_ = 0.0;
        toneFrames_ = 0;
        testRecord_.clear();
        if (cfg.testSource) {   // [dev] a source's frames are taken as a microphone's are, so they need the model
            testRecord_.reserve(kSourceRecord);
            LoadSuppressor(cfg.noiseSuppression);
        } else if (!cfg.testSamples.empty()) {   // [dev] a clip is taken as a microphone is, so it needs the model
            testRecord_.reserve((cfg.testSamples.size() + kFrameSamples - 1) / kFrameSamples);
            LoadSuppressor(cfg.noiseSuppression);
        }
        if (cfg.echoReference) echo_.Start(*cfg.echoReference);
        running_ = true;
        if (cfg.testSource)
            UE_LOGI("voice_capture: TONE mode (a drill's source in the sine's place; no device)");
        else
            UE_LOGI("voice_capture: TONE mode (%d Hz synth, %d ms on %d ms off; no device)", cfg.toneHz, cfg.toneOnMs, cfg.toneOffMs);
        return true;
    }

    LoadSuppressor(cfg.noiseSuppression);
    if (cfg.echoReference) echo_.Start(*cfg.echoReference);

    auto* ctx = new ma_context();
    if (ma_context_init(nullptr, 0, nullptr, ctx) != MA_SUCCESS) {
        UE_LOGW("voice_capture: ma_context_init failed");
        delete ctx;
        opus_encoder_destroy(enc);
        encoder_ = nullptr;
        suppressor_.Stop();
        echo_.Stop();
        return false;
    }
    context_ = ctx;

    // Device selection by name substring ("" = default).
    ma_device_id chosenId{};
    bool haveId = false;
    if (!cfg.device.empty()) {
        ma_device_info* caps = nullptr;
        ma_uint32 capCount = 0;
        if (ma_context_get_devices(ctx, nullptr, nullptr, &caps, &capCount) == MA_SUCCESS) {
            for (ma_uint32 i = 0; i < capCount; ++i) {
                if (std::strstr(caps[i].name, cfg.device.c_str())) {
                    chosenId = caps[i].id;
                    haveId = true;
                    UE_LOGI("voice_capture: device '%s'", ue_wrap::log::Text(caps[i].name).c_str());
                    break;
                }
            }
        }
        if (!haveId)
            UE_LOGW("voice_capture: no capture device matches '%s' -- using default",
                    ue_wrap::log::Text(cfg.device).c_str());
    }

    ma_device_config dc = ma_device_config_init(ma_device_type_capture);
    dc.capture.format = ma_format_s16;
    dc.capture.channels = 1;
    dc.sampleRate = kSampleRate;
    dc.dataCallback = [](ma_device* d, void* out, const void* in, ma_uint32 n) {
        CaptureDataCallback(d, out, in, n);
    };
    dc.pUserData = this;
    if (haveId) dc.capture.pDeviceID = &chosenId;

    auto* dev = new ma_device();
    if (ma_device_init(ctx, &dc, dev) != MA_SUCCESS) {
        UE_LOGW("voice_capture: ma_device_init(capture) failed -- voice runs receive-only");
        delete dev;
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
        opus_encoder_destroy(enc);
        encoder_ = nullptr;
        echo_.Stop();
        return false;
    }
    if (ma_device_start(dev) != MA_SUCCESS) {
        UE_LOGW("voice_capture: ma_device_start(capture) failed");
        ma_device_uninit(dev);
        delete dev;
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
        opus_encoder_destroy(enc);
        encoder_ = nullptr;
        echo_.Stop();
        return false;
    }
    device_ = dev;
    running_ = true;
    UE_LOGI("voice_capture: capture running (48 kHz mono, %s mode, noise suppression %s, echo cancellation %s)",
            cfg.activationMode ? "activation" : "PTT",
            !suppressor_.Running() ? "unavailable" : cfg.noiseSuppression ? "on" : "off", echo_.Running() ? "on" : "off");
    return true;
}

// Loaded whatever the setting says, so that it can be turned on while the microphone is open.
void Capture::LoadSuppressor(bool on) {
    suppress_.store(on, std::memory_order_relaxed);
    const void* weights = nullptr;
    size_t weightBytes = 0;
    if (!EmbeddedNoiseModel(weights, weightBytes) || !suppressor_.Start(weights, weightBytes))
        UE_LOGW("voice_capture: the noise model did not load; the microphone is sent as it is");
}

void Capture::Stop() {
    if (!running_) return;
    running_ = false;
    if (device_) {
        auto* dev = static_cast<ma_device*>(device_);
        ma_device_uninit(dev);  // joins the callback thread; safe to free state after
        delete dev;
        device_ = nullptr;
    }
    if (context_) {
        auto* ctx = static_cast<ma_context*>(context_);
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
    }
    if (encoder_) {
        opus_encoder_destroy(static_cast<OpusEncoder*>(encoder_));
        encoder_ = nullptr;
    }
    suppressor_.Stop();
    if (echo_.Running())
        UE_LOGI("voice_capture: the speakers' echo was %d ms behind the game's mix (-1: none was found)", echo_.DelayMs());
    echo_.Stop();
    transmitting_.store(false, std::memory_order_relaxed);
    whispering_.store(false, std::memory_order_relaxed);
    onRadio_.store(false, std::memory_order_relaxed);
    levelDb_.store(kLowestDb, std::memory_order_relaxed);
    stagingFill_ = 0;
    wasActive_ = false;
    releaseCountdown_ = 0;
    ringHead_.store(0);
    ringTail_.store(0);
}

bool Capture::PopFrame(EncodedFrame& out) {
    const uint32_t head = ringHead_.load(std::memory_order_relaxed);
    if (head == ringTail_.load(std::memory_order_acquire)) return false;
    out = ring_[head % kRingSize];
    ringHead_.store(head + 1, std::memory_order_release);
    return true;
}

void Capture::PushFrame(const EncodedFrame& f) {
    const uint32_t tail = ringTail_.load(std::memory_order_relaxed);
    if (tail - ringHead_.load(std::memory_order_acquire) >= kRingSize) return;  // full: drop
    ring_[tail % kRingSize] = f;
    ringTail_.store(tail + 1, std::memory_order_release);
}

Capture::TalkKeys Capture::ReadTalkKeys() const {
    TalkKeys k;
    // Foreground gate: two instances on one PC must not both transmit on one key, and activation-mode capture stands
    // behind it too, so there is no hot mic while alt-tabbed. Cheap user32 calls, safe on the mic thread. Tone mode is
    // exempt: the headless smoke has no focused window at all.
    k.foreground = toneMode_ || coop::input::input_owner::IsForeground();
    // Text gate: while one of OUR text fields takes the typing (the chat bar, a rebind box) or a join's cover is up, no
    // key drives the mic, one held since before the chat opened included. Whether a press was typed into a field of the
    // game's was judged at the press (coop/voice/voice_keys). KEY reads only; the activation-mode MIC path is
    // unaffected, since typing does not change the mic level.
    if (!k.foreground || coop::input::input_owner::OverlayOwnsText()) return k;
    k.ptt = coop::voice_keys::Held(coop::voice_keys::Key::Talk);
    k.whisper = coop::voice_keys::Held(coop::voice_keys::Key::Whisper);
    k.radio = coop::voice_keys::Held(coop::voice_keys::Key::Radio);
    return k;
}

bool Capture::TalkKeyHeld() const {
    const TalkKeys k = ReadTalkKeys();
    return k.ptt || k.whisper || k.radio || burstLeft_.load(std::memory_order_acquire) > 0;
}

void Capture::ProcessFrame(const int16_t* mic, TestFrame* record) {
    // The echo and the room go first: the gain, the activation level and the meter then see the voice alone. The echo goes ahead of
    // the room, and its filter hears every frame, so that it learns with the talk key up too. The drills' sine is no voice and
    // would be taken for the room.
    int16_t samples[kFrameSamples];
    std::memcpy(samples, mic, sizeof(samples));
    const bool sine = toneMode_ && cfg_.testSamples.empty() && !cfg_.testSource;
    if (!sine && !cfg_.echoWireOff) echo_.Process(samples);
    const bool suppressing = !sine && suppressor_.Running() && suppress_.load(std::memory_order_relaxed);
    const float voiceLikely = suppressing ? suppressor_.Process(samples) : 1.0f;
    if (record) {
        double energy = 0.0;
        for (const int16_t s : samples) energy += static_cast<double>(s) * s;
        record->outRms = static_cast<float>(std::sqrt(energy / kFrameSamples));
    }

    // Gain (manual dB) + the SVC 50-frame rolling-peak limiter: the applied
    // multiplier never pushes the window's peak past full scale.
    int16_t buf[kFrameSamples];
    const float gain = std::pow(10.0f, gainDb_.load(std::memory_order_relaxed) / 20.0f);
    float framePeak = 0.0f;
    for (int i = 0; i < kFrameSamples; ++i) {
        const float a = std::fabs(static_cast<float>(samples[i]));
        if (a > framePeak) framePeak = a;
    }
    peakWindow_[peakIdx_] = framePeak;
    peakIdx_ = (peakIdx_ + 1) % 50;
    float windowPeak = 1.0f;
    for (float p : peakWindow_)
        if (p > windowPeak) windowPeak = p;
    float mult = gain;
    const float maxMult = 32767.0f / windowPeak;
    if (mult > maxMult) mult = maxMult;
    for (int i = 0; i < kFrameSamples; ++i) {
        float v = static_cast<float>(samples[i]) * mult;
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        buf[i] = static_cast<int16_t>(v);
    }

    const float db = PeakDb(buf, kFrameSamples);
    levelDb_.store(db, std::memory_order_relaxed);

    // Activation. Whisper key acts as a second PTT that flags frames.
    const TalkKeys keys = ReadTalkKeys();
    const bool foreground = keys.foreground;
    // A developer burst (a drill) holds one of the three keys for a number of frames.
    const int burstLeft = burstLeft_.load(std::memory_order_acquire);
    const Burst burst = burstKind_.load(std::memory_order_relaxed);
    const bool whisperHeld = keys.whisper || (burstLeft > 0 && burst == Burst::Whisper);
    // The radio key: a third push-to-talk. Its frames are marked radio while the server rule lets the radio reach everyone.
    const bool radioKey = keys.radio || (burstLeft > 0 && burst == Burst::Radio);
    // voice_radio_hold: in push-to-talk the key counts as held; in activation it only marks the frames activation already opened as
    // radio, and never opens the voice itself.
    const bool onAir = onAir_.load(std::memory_order_relaxed);
    const bool radioOpens = radioKey || (cfg_.radioHold && !cfg_.activationMode);
    // With the rule off the key still opens the voice, and what it sends is a normal voice (a whisper with the whisper key held).
    const bool radioMarks = (RadioReaches() || cfg_.radioRuleIgnored) && (radioKey || cfg_.radioHold || onAir);
    bool wantActive = false;
    if (!muted_.load(std::memory_order_relaxed) && foreground) {
        if (cfg_.activationMode) {
            // While it is open, the level alone holds it: a word's quiet end is not much of a voice to the network.
            const bool voice = voiceLikely >= kVoiceLikely || releaseCountdown_ > 0;
            wantActive = (voice && db >= thresholdDb_.load(std::memory_order_relaxed)) || whisperHeld || radioOpens || burstLeft > 0;
        } else {
            wantActive = keys.ptt || whisperHeld || radioOpens || burstLeft > 0;
        }
    }
    // The radio holds the voice from the key's press to the end of the burst (its release frames too); another key or the
    // microphone taking the voice back from it ends the radio's burst.
    if (wantActive) radioBurst_ = radioMarks;
    if (wantActive) {
        releaseCountdown_ = cfg_.activationMode ? kVoiceDeactivationFrames : kPttReleaseFrames;
    } else if (releaseCountdown_ > 0) {
        --releaseCountdown_;
    }
    const bool active = wantActive || releaseCountdown_ > 0;

    transmitting_.store(active, std::memory_order_relaxed);
    whispering_.store(active && whisperHeld && !radioBurst_, std::memory_order_relaxed);
    onRadio_.store(active && radioBurst_, std::memory_order_relaxed);

    if (!active) {
        if (wasActive_) EmitStop();
        wasActive_ = false;
        radioBurst_ = false;
        return;
    }
    wasActive_ = true;

    EncodedFrame f{};
    if (radioBurst_) {
        if (!cfg_.radioFlagOff) f.flags |= coop::net::kVoiceFlagRadio;
        if (onAir && whisperHeld) f.flags |= coop::net::kVoiceFlagWhisper;   // for who hears it beside the speaker
    } else if (whisperHeld) {
        f.flags |= coop::net::kVoiceFlagWhisper;
    }
    const opus_int32 n = opus_encode(static_cast<OpusEncoder*>(encoder_), buf, kFrameSamples,
                                     f.opus, coop::net::kVoiceMaxOpusBytes);
    if (n <= 0) {
        static bool s_warned = false;
        if (!s_warned) {
            s_warned = true;
            UE_LOGW("voice_capture: opus_encode failed (%d)", static_cast<int>(n));
        }
        return;
    }
    f.len = static_cast<uint16_t>(n);
    PushFrame(f);
    if (record) record->sent = true;
    // A burst counts the frames it makes; the last one leaves no hangover, so the stop marker follows it.
    if (burstLeft > 0) {
        burstLeft_.store(burstLeft - 1, std::memory_order_release);
        if (burstLeft == 1) releaseCountdown_ = 0;
    }
}

void Capture::BurstFrames(int frames, Burst kind) {
    burstKind_.store(kind, std::memory_order_relaxed);
    burstLeft_.store(frames > 0 ? frames : 0, std::memory_order_release);
}

void Capture::EmitStop() {
    // SVC's burst terminator: an EMPTY frame, then encoder reset -- the
    // receiver flushes its jitter buffer + resets its decoder on it.
    EncodedFrame f{};
    f.flags = coop::net::kVoiceFlagStop;
    f.len = 0;
    PushFrame(f);
    if (encoder_) opus_encoder_ctl(static_cast<OpusEncoder*>(encoder_), OPUS_RESET_STATE);
}

void Capture::TickTone() {
    if (!running_ || !toneMode_) return;
    const int64_t now = NowMs();
    double elapsed = static_cast<double>(now - toneLastMs_) + toneCarryMs_;
    toneLastMs_ = now;
    if (elapsed > 200.0) elapsed = 200.0;  // hitch guard: cap the catch-up burst
    while (elapsed >= 20.0) {
        elapsed -= 20.0;
        int16_t buf[kFrameSamples];
        if (cfg_.testSource) {   // [dev] the source fills the frame in the sine's place
            cfg_.testSource(buf);
            ProcessFrame(buf, testRecord_.size() < kSourceRecord ? &testRecord_.emplace_back() : nullptr);
            continue;
        }
        if (!cfg_.testSamples.empty()) {   // [dev] the clip in place of the sine, its last frame padded, then silence
            const std::vector<int16_t>& clip = cfg_.testSamples;
            const size_t at = static_cast<size_t>(toneFrames_++) * kFrameSamples;
            for (size_t i = 0; i < kFrameSamples; ++i) buf[i] = at + i < clip.size() ? clip[at + i] : int16_t{0};
            ProcessFrame(buf, at < clip.size() ? &testRecord_.emplace_back() : nullptr);
            continue;
        }
        // A burst of tone then silence when the dev rows ask for it: the silent frames go through the activation state machine as a
        // quiet microphone's do, so the hangover and the stop frame leave as they would for a talker who stopped.
        const int64_t cycleFrames = static_cast<int64_t>(cfg_.toneOnMs + cfg_.toneOffMs) / 20;
        const bool silent = cycleFrames > 0 && cfg_.toneOnMs > 0 && toneFrames_ % cycleFrames >= cfg_.toneOnMs / 20;
        ++toneFrames_;
        for (int i = 0; i < kFrameSamples; ++i) {
            buf[i] = silent ? int16_t{0} : static_cast<int16_t>(8192.0 * std::sin(tonePhase_));  // ~-12 dBFS
            tonePhase_ += 2.0 * 3.14159265358979 * cfg_.toneHz / kSampleRate;
        }
        if (tonePhase_ > 2.0 * 3.14159265358979)
            tonePhase_ = std::fmod(tonePhase_, 2.0 * 3.14159265358979);
        ProcessFrame(buf);
    }
    toneCarryMs_ = elapsed;
}

std::vector<std::string> Capture::EnumerateDevices() {
    std::vector<std::string> names;
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return names;
    ma_device_info* caps = nullptr;
    ma_uint32 capCount = 0;
    if (ma_context_get_devices(&ctx, nullptr, nullptr, &caps, &capCount) == MA_SUCCESS) {
        names.reserve(capCount);
        for (ma_uint32 i = 0; i < capCount; ++i) names.emplace_back(caps[i].name);
    }
    ma_context_uninit(&ctx);
    return names;
}

}  // namespace coop::voice
