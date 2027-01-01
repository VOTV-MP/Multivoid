// coop/voice/voice_capture.h -- mic capture, then gain and limiter, then activation, then opus
// encode. A port of Simple Voice Chat's mic thread onto miniaudio, where the device callback IS
// the mic thread, because miniaudio owns it and a 20 ms cadence loop of our own would only add
// latency. The configuration is SVC's natives-unavailable one: push-to-talk or peak-dB threshold
// activation (-50 dB default), plus manual gain with the 50-frame rolling-peak limiter.
// Before all of it the echo filter, when given the game's mix, takes the speakers' sound out (coop/voice/echo_canceller), and the
// noise suppressor takes the room out (coop/voice/noise_suppressor); AGC is not ported.
// The audio constants are SVC's exactly: 48 kHz mono s16, 960-sample (20 ms) frames, opus VOIP
// with inband FEC at 5% expected loss, and an encoder reset between talk bursts through the empty
// stop frame.
//
// Threading: the miniaudio callback produces ENCODED frames into a fixed SPSC ring and the game
// thread (voice_chat::Tick) consumes them. No engine access, no session access, no allocation
// after Start. Test-tone mode skips the device: the game thread synthesizes and encodes at the
// same cadence (a machine with no microphone), a drill's clip or source function in place of the sine if given one.

#pragma once

#include "coop/net/protocol.h"
#include "coop/voice/echo_canceller.h"
#include "coop/voice/noise_suppressor.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::voice {

struct CaptureConfig {
    bool        activationMode = false;  // false = PTT (SVC default), true = voice-activation
    bool        radioHold = false;       // dev: the radio key counts as held (voice_radio_hold: the camcorder arm's speaker on the radio)
    bool        radioFlagOff = false;    // dev red: the radio key sends its frames unflagged (voice_radio_flag_off)
    bool        radioRuleIgnored = false;  // dev red: the radio key marks whatever voice.radio_reach_all says (radio_rule_red=mark)
    float       thresholdDb = -50.0f;    // activation-mode peak threshold
    float       gainDb = 0.0f;           // manual mic gain (-40..+24)
    std::string device;                  // capture device name substring ("" = system default)
    bool        noiseSuppression = true;  // voice.noise_suppression (the sine of a test tone is never suppressed)
    // What the speakers are given, for the echo filter (voice.echo_cancellation): the game's mix. It must outlive Stop. Null: no
    // filter. The sine of a test tone is never filtered.
    const ue_wrap::game_mix_tap::Ring* echoReference = nullptr;
    bool        echoWireOff = false;     // dev red: the filter runs and the frames pass it by (echo_wire_off)
    bool        testTone = false;       // dev: a sine instead of a mic (no device opened)
    int         toneHz = 440;            // dev: the test tone's frequency
    int         toneOnMs = 0;            // dev: a burst of tone lasts this long (0 = the tone never stops)
    int         toneOffMs = 0;           // dev: and silence this long follows it
    // dev: the noise drill's clip (coop/dev/noise_drill), with testTone: TickTone feeds these samples in place of the sine, once,
    // then silence, and the suppressor takes them as it takes a microphone. Empty: the sine.
    std::vector<int16_t> testSamples;
    // dev: with testTone, fills one 20 ms frame (960 samples) in place of the sine and of testSamples. TickTone calls it on its
    // thread for each frame, and the suppressor takes the frames as it takes a microphone's. Empty: none.
    std::function<void(int16_t* frame)> testSource;
};

// [dev] What became of one 20 ms frame of CaptureConfig::testSamples or testSource.
struct TestFrame {
    bool  sent = false;   // an audio frame left for it (the stop marker is none)
    // The RMS of it after the echo filter and the suppressor, before the gain, in int16 units (of the samples as they came with
    // both off).
    float outRms = 0.f;
};

// One encoded frame leaving the capture side (the VoiceFramePayload minus seq
// -- the facade stamps seq so loopback and wire share one counter).
struct EncodedFrame {
    uint8_t  flags = 0;   // kVoiceFlag*
    uint16_t len = 0;     // 0 for the stop marker
    uint8_t  opus[coop::net::kVoiceMaxOpusBytes];
};

// [dev] Which talk key a developer burst holds: push-to-talk, the whisper key or the radio key.
enum class Burst : uint8_t { Talk, Whisper, Radio };

class Capture {
public:
    // Open the device (or arm tone mode) + create the encoder. False on
    // device/encoder failure (voice then runs receive-only; logged).
    bool Start(const CaptureConfig& cfg);
    void Stop();
    bool running() const { return running_; }

    // Game thread: pop one encoded frame (SPSC consumer). False when empty.
    bool PopFrame(EncodedFrame& out);

    // Tone mode only: synthesize+encode pending 20 ms frames (20 ms cadence
    // accumulator). No-op when a real device is running.
    void TickTone();
    // [dev] One entry for each frame fed so far, in order: of testSamples' clip, or of testSource (its first 30000, ten
    // minutes). TickTone's thread.
    const std::vector<TestFrame>& TestRecord() const { return testRecord_; }
    // [dev] Whether the noise model is loaded, in tone mode or with the device open. The starting thread.
    bool SuppressorRunning() const { return suppressor_.Running(); }
    // [dev] Whether the echo filter is started. The starting thread.
    bool EchoRunning() const { return echo_.Running(); }

    // UI surface (any thread; atomics).
    bool  IsTransmitting() const { return transmitting_.load(std::memory_order_relaxed); }
    bool  IsWhispering() const { return whispering_.load(std::memory_order_relaxed); }
    // What is sent now goes over the radio: the radio key is held while the radio reaches everyone, or its release hangover is
    // still sending.
    bool  IsOnRadio() const { return onRadio_.load(std::memory_order_relaxed); }
    // [dev] The voice drills: the next `frames` frames are sent as if `kind`'s key were held, exactly that many with no release
    // hangover, and then the stop marker. Any thread.
    void  BurstFrames(int frames, Burst kind);
    // The last burst's frames are all made and its stop marker is too (true before any burst).
    bool  BurstIdle() const { return burstLeft_.load(std::memory_order_acquire) == 0 && !transmitting_.load(std::memory_order_relaxed); }
    // Any of the three talk keys is held now (coop/voice/voice_keys), behind the same gates a frame reads them through,
    // or a developer burst waits. Answers with no device open. Any thread.
    bool  TalkKeyHeld() const;
    // The last frame's peak in dB after the gain, muted or not; kept while no frame comes. Any thread.
    float MicLevelDb() const { return levelDb_.load(std::memory_order_relaxed); }
    void  SetMuted(bool m) { muted_.store(m, std::memory_order_relaxed); }
    bool  Muted() const { return muted_.load(std::memory_order_relaxed); }

    // Live-tunable from the settings rows' subscribers (atomics; the callback reads per frame).
    void SetGainDb(float db) { gainDb_.store(db, std::memory_order_relaxed); }
    void SetThresholdDb(float db) { thresholdDb_.store(db, std::memory_order_relaxed); }
    void SetNoiseSuppression(bool on) { suppress_.store(on, std::memory_order_relaxed); }
    // The server rule voice.radio_reach_all: off, the radio key opens the voice and no frame is marked radio.
    void SetRadioReaches(bool all) { radioReaches_.store(all, std::memory_order_relaxed); }
    // A walkie-talkie is on the air (coop/voice/walkie): all the microphone sends is marked radio. What opens it stays the talk
    // mode's: any talk key in push-to-talk, the level in activation.
    void SetOnAir(bool on) { onAir_.store(on, std::memory_order_relaxed); }
    bool RadioReaches() const { return radioReaches_.load(std::memory_order_relaxed); }
    bool  ActivationMode() const { return cfg_.activationMode; }

    // Capture-device names for the menu picker (one-shot enumeration; safe
    // before/after Start).
    static std::vector<std::string> EnumerateDevices();

private:
    // The talk keys as they read now.
    struct TalkKeys {
        bool foreground = false;  // our window has the focus (always, in tone mode): the whole voice stands behind it
        bool ptt = false, whisper = false, radio = false;  // taken and held, and no text field of ours owns the keys
    };
    TalkKeys ReadTalkKeys() const;
    void ProcessFrame(const int16_t* samples, TestFrame* record = nullptr);  // one 960-sample frame through the state machine
    void LoadSuppressor(bool on);   // the embedded model, whatever `on` says; `on` is the setting's word
    void EmitStop();
    void PushFrame(const EncodedFrame& f);

    // Device-callback accumulation (callback delivers arbitrary counts).
    int16_t staging_[960] = {};
    int     stagingFill_ = 0;

    // Activation state machine.
    int  releaseCountdown_ = 0;  // frames left to keep transmitting after the key/level dropped
    bool wasActive_ = false;

    // 50-frame rolling peak window (the SVC limiter).
    float peakWindow_[50] = {};
    int   peakIdx_ = 0;

    // Tone mode.
    bool   toneMode_ = false;
    double tonePhase_ = 0.0;
    int64_t toneFrames_ = 0;  // 20 ms frames synthesized: where the burst cycle stands
    int64_t toneLastMs_ = 0;
    double  toneCarryMs_ = 0.0;
    std::vector<TestFrame> testRecord_;   // [dev] sized at Start for the clip or the source, filled by TickTone

    // SPSC ring (callback producer -> game-thread consumer).
    static constexpr uint32_t kRingSize = 16;  // power of two
    EncodedFrame ring_[kRingSize];
    std::atomic<uint32_t> ringHead_{0};  // consumer
    std::atomic<uint32_t> ringTail_{0};  // producer

    std::atomic<bool>  transmitting_{false};
    std::atomic<bool>  whispering_{false};
    std::atomic<bool>  onRadio_{false};
    bool radioBurst_ = false;   // the burst going out (its release frames too) is the radio's
    std::atomic<int>  burstLeft_{0};      // BurstFrames: frames still to make
    std::atomic<Burst> burstKind_{Burst::Talk};  // and the key they hold
    std::atomic<bool>  muted_{false};
    std::atomic<float> levelDb_{-127.0f};
    std::atomic<float> gainDb_{0.0f};
    std::atomic<float> thresholdDb_{-50.0f};
    std::atomic<bool>  radioReaches_{true};
    std::atomic<bool>  onAir_{false};

    std::atomic<bool>  suppress_{true};
    EchoCanceller echo_;           // started and ended where the suppressor is, and run ahead of it
    NoiseSuppressor suppressor_;   // between Start and Stop the device callback's, in tone mode TickTone's

    CaptureConfig cfg_{};
    bool running_ = false;
    void* encoder_ = nullptr;   // OpusEncoder*
    void* device_ = nullptr;    // ma_device* (heap; null in tone mode)
    void* context_ = nullptr;   // ma_context* (heap; device-name selection)

    friend void CaptureDataCallback(void*, void*, const void*, unsigned int);
};

}  // namespace coop::voice
