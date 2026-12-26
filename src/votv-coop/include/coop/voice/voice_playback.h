// coop/voice/voice_playback.h -- receive-side voice: a per-slot jitter buffer, PLC and opus decode on the game thread, then one of two
// outputs chosen by voice.through_game: per-slot PCM rings that a miniaudio callback mixes and pans (off), or voice_engine_play, the
// game's own audio (on; no device is opened). A faithful Simple Voice Chat port, summarised in docs/voice-and-chat.md; the numbers that
// make it faithful are a jitter threshold of 3 frames (in order delivers at once, out of order sorts, an overflow pops the oldest, a stop
// marker flushes the buffer and resets lastSeq and the decoder), a gap of up to 5 frames covered by opus PLC and a wider one resetting
// the decoder, dupes dropped, ~100 ms of prebuffer (5 frames) before a ring channel plays again after silence, the distance gain of
// voice_gain.h with its pan and walls, talking = decoded <250 ms.
// Threading: OnFrame, TickDecode, SetListener, SetSpeaker, SlotGain and SetThroughGame are GAME THREAD; the miniaudio callback touches
// only the PCM rings (SPSC), the position atomics, the range and walls atomics (distanceCm_, walls_) and the row's default
// (DefaultRangeCm(), a constant read), and makes no engine access. No allocation after Start beyond the lazily created per-slot
// opus decoders.

#pragma once

#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/voice/radio_fx.h"
#include "coop/voice/radio_signal.h"
#include "coop/voice/voice_gain.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::voice {

// The channel after the players': a voice on the radio that is nobody's now (coop/voice/radio_haunt). It has no place in the world.
inline constexpr int kGhostSlot = coop::players::kMaxPeers;
inline constexpr int kChannels = kGhostSlot + 1;

struct PlaybackConfig {
    std::string device;          // output device name substring ("" = system default)
    float volume = 1.0f;         // master voice volume 0..3 (SVC range)
    float distanceCm = 4800.0f;  // proximity radius (whisper = half)
    int   jitterThreshold = 3;   // 0 disables buffering
    int   prebufferFrames = 5;   // ~100 ms latency floor
    bool  throughGame = true;    // voice.through_game: the game's audio plays the voices and no device is opened
};

// [dev] What a slot's voice has been handed on as, for the voice engine drill: the frames pushed to the output (PLC fills too) by their
// radio flag, and the stop markers. Cumulative over the process. Game thread.
struct SlotCounts {
    uint64_t radioFrames = 0;
    uint64_t otherFrames = 0;
    uint64_t stops = 0;
};

class Playback {
public:
    // False when the output device failed to open (never in through-game mode, which opens none).
    bool Start(const PlaybackConfig& cfg);
    void Stop();
    bool running() const { return running_; }

    // Game thread: switch the output. Every open voice ends and every channel's stream state resets, then the miniaudio device closes
    // (on) or opens on the configured device (off). False when that device failed to open. A Start that failed on the device is
    // made good here. Only between Start and Stop.
    bool SetThroughGame(bool on);
    bool ThroughGame() const { return throughGame_; }

    // Game thread: `slot`'s volume multiplier for the engine voice: the shared distance gain (when `positional` and the speaker's
    // position was snapshotted) with its walls' loss, times the master and per-player volumes, with no pan. True when the position was used.
    bool SlotGain(int slot, bool positional, float& gain) const;

    // Game thread: one wire frame for `slot` (jitter-buffer insert).
    void OnFrame(int slot, const coop::net::VoiceFramePayload& f);

    // Game thread: drain jitter buffers -> decode/PLC -> PCM rings.
    void TickDecode();

    // Game thread: what stands between `slot` and the listener (voice_walls: 0 open, 1 a wall, 2 several).
    void SetObstruction(int slot, float obstruction);
    // Game thread: the low-pass a wall puts on `slot`'s voice, as a cutoff.
    float SlotCutoffHz(int slot) const;
    // The newest frame was whispered (the radius it is heard in). Any thread.
    bool Whispering(int slot) const;

    // Game thread: position snapshots for the mixer (atomics).
    void SetListener(float x, float y, float z, float yawDeg);
    void SetSpeaker(int slot, float x, float y, float z, bool valid);

    // Game thread: drop a channel's stream state -- when its peer left, and for every slot at Stop,
    // which also runs at a device reopen while everyone stays. The per-person volume is not stream
    // state: voice_chat resets it where the person leaves.
    void ResetSlot(int slot);

    // Icon surface (any thread). True if a frame decoded < 250 ms ago.
    bool IsTalking(int slot, bool* whispering = nullptr) const;
    // Whether this player's own radio hears: off, a voice marked radio is played as the plain voice it also is, from its
    // speaker and no farther than the range (coop/voice/walkie). Game thread.
    // `nearAsVoice`: a radio voice whose speaker stands beside the listener is played as the plain voice too: a walkie-talkie is
    // always on the air, and two who talk face to face would hear each other through its static.
    void SetRadioHeard(bool heard, bool nearAsVoice) { radioHeard_ = heard; nearAsVoice_ = nearAsVoice; }
    // What the way to the radio tower costs (coop/voice/radio_signal). Game thread.
    void SetRadioField(const RadioField& field) { radioField_ = field; }
    // The ghost channel's loss, and its samples, 48 kHz mono, fed a frame ahead of the sound as a decoded voice is; its opus frames go
    // through OnFrame. Game thread.
    void SetGhostLoss(float loss) { channels_[kGhostSlot].loss.store(loss, std::memory_order_relaxed); }
    void FeedGhost(const int16_t* samples, int count);
    // While it is so, no radio voice has any static under it. Any thread.
    void SetHushed(bool on) { hushed_.store(on, std::memory_order_relaxed); }
    bool Hushed() const { return hushed_.load(std::memory_order_relaxed); }
    // What `slot`'s radio voice lost on its way: the worse of the speaker's place and the listener's, as of its newest frame. Any thread.
    float RadioLoss(int slot) const;
    // Whether `slot`'s voice is coming over the radio (its newest frame's flag, decoded < 250 ms ago, and the radio hears). Any thread.
    bool IsOnRadio(int slot) const;
    // [dev] The voice engine drill's counts of `slot`'s voice. Game thread.
    SlotCounts CountsOf(int slot) const;

    // Game thread: the frames of `slot` that still wait for their order are not to be played.
    void DropHeld(int slot);

    // Game thread: sound of this machine's own making on `slot`'s channel, heard as radio (voice_chat's jam static, on the
    // player's own channel). EndLocal ends the channel's engine voice; the device's rings run dry by themselves.
    void PlayLocal(int slot, const int16_t* samples, int count);
    void EndLocal(int slot);

    // Live-tunable.
    void SetMasterVolume(float v) { masterVolume_.store(v, std::memory_order_relaxed); }
    float MasterVolume() const { return masterVolume_.load(std::memory_order_relaxed); }
    // The proximity range (cm; 0 = unlimited): the session's voice.distance_cm, applied live by
    // the row's subscriber; the mixer thread reads it.
    void SetDistanceCm(float cm) { distanceCm_.store(cm, std::memory_order_relaxed); }
    float DistanceCm() const { return distanceCm_.load(std::memory_order_relaxed); }
    // Whether walls muffle voices: the session's voice.walls, applied live by the row's subscriber; the mixer thread reads it.
    void SetWalls(bool on) { walls_.store(on, std::memory_order_relaxed); }
    bool Walls() const { return walls_.load(std::memory_order_relaxed); }
    void SetSlotVolume(int slot, float v);
    float SlotVolume(int slot) const;

    static std::vector<std::string> EnumerateDevices();

private:
    struct Channel {
        // Jitter buffer (GT only).
        coop::net::VoiceFramePayload buf[16];
        int   bufCount = 0;
        bool  flushing = false;
        int64_t lastSeq = -1;
        void* decoder = nullptr;  // OpusDecoder* (lazy)

        // PCM ring: the game thread produces in TickDecode, the audio callback consumes. The
        // monotonic counters are 64-bit because 32-bit ones wrap after ~24.8 h of continuous talk
        // on one channel.
        static constexpr uint32_t kRingSamples = 48000;  // 1 s
        int16_t ring[kRingSamples];
        std::atomic<uint64_t> ringWrite{0};
        std::atomic<uint64_t> ringRead{0};
        std::atomic<bool> primed{false};

        // TalkCache + per-frame whisper state (icons + attenuation radius).
        std::atomic<int64_t> lastFrameMs{0};
        std::atomic<bool> whispering{false};
        std::atomic<bool> radio{false};   // the newest frame came over the radio: one level, no distance, static
        // The radio's sound for this channel: the audio callback's alone, started as each transmission starts.
        RadioFx fx;
        bool fxOn = false;
        SlotCounts counts;   // the drill's: the game thread's alone

        // Mixer position (GT writes, callback reads; per-component atomics --
        // a torn read across components misplaces one 10 ms block, inaudible).
        std::atomic<float> posX{0}, posY{0}, posZ{0};
        std::atomic<bool> posValid{false};
        std::atomic<float> obstruction{0};
        // The audio callback's alone: the gains the last block ended on, which the next one glides from, and the walls' low-pass.
        float gainL = 0, gainR = 0;
        bool  gainSet = false;
        WallFilter wall;
        std::atomic<float> loss{0};   // RadioLoss, 0 to 1
        bool beside = false;   // the speaker stands beside the listener (HeardFlags); game thread

        std::atomic<float> volume{1.0f};
    };

    void DeliverInOrder(Channel& ch, const coop::net::VoiceFramePayload& f);
    void PushPcm(Channel& ch, const int16_t* samples, int count, uint8_t flags);
    void MixOutput(float* out, uint32_t frameCount);
    bool OpenDevice();
    void CloseDevice();

    Channel channels_[kChannels];
    std::atomic<bool> hushed_{false};
    std::string deviceName_;
    bool throughGame_ = false;
    // The frame's flags as this player hears them: without the radio's when it is heard as the plain voice.
    uint8_t HeardFlags(Channel& ch, uint8_t flags) const;
    RadioField radioField_;     // game thread, as the frames are
    bool nearAsVoice_ = false;  // game thread
    bool radioHeard_ = true;    // this player's radio hears (SetRadioHeard); game thread, as the frames are

    std::atomic<float> listenerX_{0}, listenerY_{0}, listenerZ_{0}, listenerYaw_{0};
    std::atomic<float> masterVolume_{1.0f};
    std::atomic<float> distanceCm_{4800.0f};
    std::atomic<bool> walls_{true};
    int jitterThreshold_ = 3;
    int prebufferFrames_ = 5;

    bool running_ = false;
    void* device_ = nullptr;   // ma_device*
    void* context_ = nullptr;  // ma_context*

    friend void PlaybackDataCallback(void*, void*, const void*, unsigned int);
};

}  // namespace coop::voice
