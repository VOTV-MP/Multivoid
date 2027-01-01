// coop/voice/voice_playback.cpp -- see coop/voice/voice_playback.h.

#include "coop/voice/voice_playback.h"

#include "coop/voice/voice_engine_play.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include <miniaudio.h>
#include <opus.h>

namespace coop::voice {

namespace {

constexpr float kBesideCm = 1000.0f, kBesideLeaveCm = 1300.0f;   // a speaker this near is heard by the ear; apart, so it does not flicker
constexpr float kLostLoss = 0.9f, kLostReach = 3.0f;             // where the radio is all but gone the ear is asked this much further out
constexpr int kSampleRate = 48000;
constexpr int kFrameSamples = 960;       // 20 ms
constexpr int kMaxPlcFrames = 5;         // SVC output_buffer_size: gap compensation cap
constexpr int64_t kTalkTimeoutMs = 250;  // SVC TalkCache
constexpr float kPi = 3.14159265358979f;

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

// miniaudio playback callback (pUserData = the Playback*); f32 stereo out.
void PlaybackDataCallback(void* dev, void* out, const void* /*in*/, unsigned int frameCount) {
    auto* device = static_cast<ma_device*>(dev);
    auto* self = static_cast<Playback*>(device->pUserData);
    if (!self || !out) return;
    self->MixOutput(static_cast<float*>(out), frameCount);
}

bool Playback::Start(const PlaybackConfig& cfg) {
    if (running_) return true;
    masterVolume_.store(cfg.volume, std::memory_order_relaxed);
    distanceCm_.store(cfg.distanceCm, std::memory_order_relaxed);
    jitterThreshold_ = cfg.jitterThreshold;
    prebufferFrames_ = cfg.prebufferFrames;
    deviceName_ = cfg.device;
    throughGame_ = cfg.throughGame;
    if (!throughGame_ && !OpenDevice()) return false;
    running_ = true;
    UE_LOGI("voice_playback: running (%s, radius %.0f cm, jitter %d, prebuffer %d)",
            throughGame_ ? "through the game's sound" : "own output device", distanceCm_.load(std::memory_order_relaxed),
            jitterThreshold_, prebufferFrames_);
    return true;
}

bool Playback::OpenDevice() {
    auto* ctx = new ma_context();
    if (ma_context_init(nullptr, 0, nullptr, ctx) != MA_SUCCESS) {
        UE_LOGW("voice_playback: ma_context_init failed");
        delete ctx;
        return false;
    }
    context_ = ctx;

    ma_device_id chosenId{};
    bool haveId = false;
    if (!deviceName_.empty()) {
        ma_device_info* outs = nullptr;
        ma_uint32 outCount = 0;
        if (ma_context_get_devices(ctx, &outs, &outCount, nullptr, nullptr) == MA_SUCCESS) {
            for (ma_uint32 i = 0; i < outCount; ++i) {
                if (std::strstr(outs[i].name, deviceName_.c_str())) {
                    chosenId = outs[i].id;
                    haveId = true;
                    UE_LOGI("voice_playback: device '%s'", ue_wrap::log::Text(outs[i].name).c_str());
                    break;
                }
            }
        }
        if (!haveId)
            UE_LOGW("voice_playback: no output device matches '%s' -- using default",
                    ue_wrap::log::Text(deviceName_).c_str());
    }

    ma_device_config dc = ma_device_config_init(ma_device_type_playback);
    dc.playback.format = ma_format_f32;
    dc.playback.channels = 2;
    dc.sampleRate = kSampleRate;
    dc.dataCallback = [](ma_device* d, void* o, const void* i, ma_uint32 n) {
        PlaybackDataCallback(d, o, i, n);
    };
    dc.pUserData = this;
    if (haveId) dc.playback.pDeviceID = &chosenId;

    auto* dev = new ma_device();
    if (ma_device_init(ctx, &dc, dev) != MA_SUCCESS) {
        UE_LOGW("voice_playback: ma_device_init(playback) failed -- voice muted locally");
        delete dev;
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
        return false;
    }
    if (ma_device_start(dev) != MA_SUCCESS) {
        UE_LOGW("voice_playback: ma_device_start(playback) failed");
        ma_device_uninit(dev);
        delete dev;
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
        return false;
    }
    device_ = dev;
    UE_LOGI("voice_playback: output device running (48 kHz stereo f32)");
    return true;
}

void Playback::Stop() {
    if (!running_) return;
    running_ = false;
    CloseDevice();
    for (int i = 0; i < kChannels; ++i) ResetChannel(i);
    coop::voice::engine_play::EndAll();   // the drained components too: nothing of this session plays on
}

bool Playback::SetThroughGame(bool on) {
    if (on == throughGame_) return on || device_;   // a device that did not open is not reported as open
    throughGame_ = on;
    if (!running_) {   // our own device had failed to open, so the playback never started; now it needs none
        running_ = true;
        return true;
    }
    coop::voice::engine_play::EndAll();
    if (on) {
        CloseDevice();   // joins the callback: the rings are safe to reset after
        for (int i = 0; i < kChannels; ++i) ResetChannel(i);
        return true;
    }
    for (int i = 0; i < kChannels; ++i) ResetChannel(i);
    return OpenDevice();
}

bool Playback::ChannelGain(int channel, bool positional, float& gain) const {
    gain = 0.f;
    if (!InRange(channel)) return false;
    const Channel& ch = channels_[channel];
    float g = 1.0f;
    const bool positioned = positional && ch.posValid.load(std::memory_order_relaxed);
    if (positioned) {
        const float dx = ch.posX.load(std::memory_order_relaxed) - listenerX_.load(std::memory_order_relaxed);
        const float dy = ch.posY.load(std::memory_order_relaxed) - listenerY_.load(std::memory_order_relaxed);
        const float dz = ch.posZ.load(std::memory_order_relaxed) - listenerZ_.load(std::memory_order_relaxed);
        g = DistanceGain(std::sqrt(dx * dx + dy * dy + dz * dz), dz, distanceCm_.load(std::memory_order_relaxed),
                         ch.whispering.load(std::memory_order_relaxed), Walls()) *
            NearFieldMakeup(std::sqrt(dx * dx + dy * dy + dz * dz)) * WallGain(ch.obstruction.load(std::memory_order_relaxed));
    }
    gain = g * masterVolume_.load(std::memory_order_relaxed) * VolumeOfPerson(channel);
    return positioned;
}

float Playback::VolumeOfPerson(int channel) const {
    if (IsToy(channel) && toyIgnoresPerson_.load(std::memory_order_relaxed)) return 1.0f;
    if (channel == kGhostChannel) return 1.0f;   // nobody's
    return personVolume_[PersonOf(channel)].load(std::memory_order_relaxed);
}

bool Playback::DrillPlaceOf(int channel, float (&at)[3]) const {
    if (!InRange(channel) || !channels_[channel].posValid.load(std::memory_order_relaxed)) return false;
    at[0] = channels_[channel].posX.load(std::memory_order_relaxed);
    at[1] = channels_[channel].posY.load(std::memory_order_relaxed);
    at[2] = channels_[channel].posZ.load(std::memory_order_relaxed);
    return true;
}

void Playback::SetObstruction(int channel, float obstruction) {
    if (!InRange(channel)) return;
    channels_[channel].obstruction.store(obstruction, std::memory_order_relaxed);
}

float Playback::ChannelCutoffHz(int channel) const {
    if (!InRange(channel)) return WallCutoffHz(0.0f);
    return WallCutoffHz(channels_[channel].obstruction.load(std::memory_order_relaxed));
}

bool Playback::Whispering(int channel) const {
    return InRange(channel) && channels_[channel].whispering.load(std::memory_order_relaxed);
}

void Playback::CloseDevice() {
    if (device_) {
        auto* dev = static_cast<ma_device*>(device_);
        ma_device_uninit(dev);  // joins the callback; rings are safe to reset after
        delete dev;
        device_ = nullptr;
    }
    if (context_) {
        auto* ctx = static_cast<ma_context*>(context_);
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
    }
}

void Playback::ResetChannel(int channel) {
    if (!InRange(channel)) return;
    coop::voice::engine_play::EndChannel(channel);
    Channel& ch = channels_[channel];
    ch.bufCount = 0;
    ch.flushing = false;
    ch.lastSeq = -1;
    if (ch.decoder) {
        opus_decoder_destroy(static_cast<OpusDecoder*>(ch.decoder));
        ch.decoder = nullptr;
    }
    ch.ringWrite.store(0);
    ch.ringRead.store(0);
    ch.primed.store(false);
    ch.lastFrameMs.store(0);
    ch.whispering.store(false);
    ch.radio.store(false);
    ch.posValid.store(false);
    ch.obstruction.store(0.0f);
}

void Playback::SetListener(float x, float y, float z, float yawDeg) {
    listenerX_.store(x, std::memory_order_relaxed);
    listenerY_.store(y, std::memory_order_relaxed);
    listenerZ_.store(z, std::memory_order_relaxed);
    listenerYaw_.store(yawDeg, std::memory_order_relaxed);
}

void Playback::SetSpeaker(int channel, float x, float y, float z, bool valid) {
    if (!InRange(channel)) return;
    Channel& ch = channels_[channel];
    ch.posX.store(x, std::memory_order_relaxed);
    ch.posY.store(y, std::memory_order_relaxed);
    ch.posZ.store(z, std::memory_order_relaxed);
    ch.posValid.store(valid, std::memory_order_relaxed);
}

void Playback::SetPersonVolume(int slot, float v) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    personVolume_[slot].store(v, std::memory_order_relaxed);
}

float Playback::PersonVolume(int slot) const {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return 1.0f;
    return personVolume_[slot].load(std::memory_order_relaxed);
}

bool Playback::IsTalking(int channel, bool* whispering) const {
    // `whispering` is written on EVERY return, not only the talking one: an out-param the caller
    // has to pre-initialise to read it safely is one a future caller will not.
    if (whispering) *whispering = false;
    if (!InRange(channel)) return false;
    const Channel& ch = channels_[channel];
    const int64_t last = ch.lastFrameMs.load(std::memory_order_relaxed);
    if (last == 0 || NowMs() - last >= kTalkTimeoutMs) return false;
    if (whispering) *whispering = ch.whispering.load(std::memory_order_relaxed);
    return true;
}

bool Playback::IsOnRadio(int channel) const {
    if (!InRange(channel)) return false;
    const Channel& ch = channels_[channel];
    const int64_t last = ch.lastFrameMs.load(std::memory_order_relaxed);
    return ch.radio.load(std::memory_order_relaxed) && last != 0 && NowMs() - last < kTalkTimeoutMs;
}

float Playback::RadioLoss(int channel) const {
    return InRange(channel) ? channels_[channel].loss.load(std::memory_order_relaxed) : 0.0f;
}

ChannelCounts Playback::CountsOf(int channel) const {
    if (!InRange(channel)) return ChannelCounts{};
    return channels_[channel].counts;
}

// ---- jitter buffer (the SVC AudioPacketBuffer port; GT only) ----

void Playback::OnFrame(int channel, const coop::net::VoiceFramePayload& f) {
    if (!InRange(channel) || !running_) return;
    Channel& ch = channels_[channel];

    if (jitterThreshold_ <= 0) {
        DeliverInOrder(ch, f);
        return;
    }
    // Stop marker: flag a full drain (deliver everything buffered, in order,
    // then the stop itself resets the stream state).
    if ((f.flags & coop::net::kVoiceFlagStop) != 0) ch.flushing = true;

    // In-order fast path: empty buffer + exactly-next (or first) seq.
    if (ch.bufCount == 0 && !ch.flushing &&
        (ch.lastSeq < 0 || static_cast<int64_t>(f.seq) == ch.lastSeq + 1)) {
        DeliverInOrder(ch, f);
        return;
    }
    // Insert sorted by seq (drop if full pre-pop fails -- shouldn't happen).
    if (ch.bufCount >= 16) {
        DeliverInOrder(ch, ch.buf[0]);  // pop oldest (accept the gap)
        std::memmove(&ch.buf[0], &ch.buf[1], sizeof(ch.buf[0]) * (--ch.bufCount));
    }
    int at = ch.bufCount;
    while (at > 0 && ch.buf[at - 1].seq > f.seq) --at;
    std::memmove(&ch.buf[at + 1], &ch.buf[at], sizeof(ch.buf[0]) * (ch.bufCount - at));
    ch.buf[at] = f;
    ++ch.bufCount;

    // Past the threshold (or flushing): deliver from the front.
    while (ch.bufCount > 0 && (ch.flushing || ch.bufCount > jitterThreshold_)) {
        coop::net::VoiceFramePayload head = ch.buf[0];
        std::memmove(&ch.buf[0], &ch.buf[1], sizeof(ch.buf[0]) * (--ch.bufCount));
        DeliverInOrder(ch, head);
    }
    if (ch.bufCount == 0) ch.flushing = false;
}

void Playback::TickDecode() {
    if (!running_) return;
    // The jitter buffer delivers eagerly from OnFrame; this drain covers the
    // threshold residue when a burst pauses (deliver aged frames so a short
    // utterance under the threshold still plays out).
    for (int channel = 0; channel < kChannels; ++channel) {
        Channel& ch = channels_[channel];
        if (ch.bufCount == 0) continue;
        const int64_t last = ch.lastFrameMs.load(std::memory_order_relaxed);
        // No new frame for ~100 ms but residue buffered: drain it.
        if (last != 0 && NowMs() - last > 100) {
            while (ch.bufCount > 0) {
                coop::net::VoiceFramePayload head = ch.buf[0];
                std::memmove(&ch.buf[0], &ch.buf[1], sizeof(ch.buf[0]) * (--ch.bufCount));
                DeliverInOrder(ch, head);
            }
            ch.flushing = false;
        }
    }
}

// ---- seq handling + decode (the SVC AudioChannel port; GT only) ----

uint8_t Playback::HeardFlags(Channel& ch, uint8_t flags) const {
    if (&ch == &channels_[kGhostChannel]) return coop::net::kVoiceFlagRadio;   // its loss is told, and no radio of this player is asked
    if ((flags & coop::net::kVoiceFlagRadio) == 0) return flags;
    // Both ends must reach the tower: the worse of the two is the way's.
    const bool placed = ch.posValid.load(std::memory_order_relaxed);
    float loss = RadioLossAt(radioField_, listenerX_.load(std::memory_order_relaxed), listenerY_.load(std::memory_order_relaxed),
                             listenerZ_.load(std::memory_order_relaxed));
    if (placed)
        loss = std::max(loss, RadioLossAt(radioField_, ch.posX.load(std::memory_order_relaxed), ch.posY.load(std::memory_order_relaxed),
                                          ch.posZ.load(std::memory_order_relaxed)));
    loss = std::min(loss, 1.0f);
    ch.loss.store(loss, std::memory_order_relaxed);
    bool beside = false;
    if (nearAsVoice_ && placed) {
        const float dx = ch.posX.load(std::memory_order_relaxed) - listenerX_.load(std::memory_order_relaxed);
        const float dy = ch.posY.load(std::memory_order_relaxed) - listenerY_.load(std::memory_order_relaxed);
        const float dz = ch.posZ.load(std::memory_order_relaxed) - listenerZ_.load(std::memory_order_relaxed);
        const float range = distanceCm_.load(std::memory_order_relaxed);
        float reach = (ch.beside ? kBesideLeaveCm : kBesideCm) * (loss >= kLostLoss ? kLostReach : 1.0f);
        if (range > 0.0f && reach > range * 0.5f) reach = range * 0.5f;
        beside = dx * dx + dy * dy + dz * dz < reach * reach;
    }
    ch.beside = beside;
    return radioHeard_ && !beside ? flags : static_cast<uint8_t>(flags & ~coop::net::kVoiceFlagRadio);
}

void Playback::DeliverInOrder(Channel& ch, const coop::net::VoiceFramePayload& f) {
    if ((f.flags & coop::net::kVoiceFlagStop) != 0 || f.opusLen == 0) {
        // Burst end: reset stream state; the decoder starts the next burst fresh.
        ++ch.counts.stops;
        const int channel = static_cast<int>(&ch - channels_);
        if (throughGame_) coop::voice::engine_play::OnStop(channel);
        if (throughGame_ && IsMouth(channel) && streamed_[channel]) coop::voice::engine_play::OnStop(ToyOf(channel));
        ch.lastSeq = -1;
        if (ch.decoder)
            opus_decoder_ctl(static_cast<OpusDecoder*>(ch.decoder), OPUS_RESET_STATE);
        return;
    }
    if (!ch.decoder) {
        int err = 0;
        ch.decoder = opus_decoder_create(kSampleRate, 1, &err);
        if (!ch.decoder || err != OPUS_OK) {
            ch.decoder = nullptr;
            return;
        }
    }
    const int64_t seq = static_cast<int64_t>(f.seq);
    if (ch.lastSeq >= 0 && seq <= ch.lastSeq) {
        // A HUGE backward jump is the u32 wire seq wrapping (or a sender stream reset that lost its
        // stop marker) -- a new burst, not a late duplicate. Reset the stream state and decode this
        // frame fresh.
        if (ch.lastSeq - seq <= (int64_t{1} << 30)) return;  // dupe / too-late reorder
        ch.lastSeq = -1;
        opus_decoder_ctl(static_cast<OpusDecoder*>(ch.decoder), OPUS_RESET_STATE);
    }
    // Before any of this frame's samples (its PLC fill too) reach the mixer: a radio burst's first frame is heard as radio.
    const uint8_t flags = HeardFlags(ch, f.flags);
    ch.radio.store((flags & coop::net::kVoiceFlagRadio) != 0, std::memory_order_relaxed);
    if (ch.lastSeq >= 0) {
        const int64_t gap = seq - (ch.lastSeq + 1);
        if (gap > 0 && gap <= kMaxPlcFrames) {
            // Opus PLC for the missing frames.
            int16_t plc[kFrameSamples];
            for (int64_t i = 0; i < gap; ++i) {
                const int n = opus_decode(static_cast<OpusDecoder*>(ch.decoder), nullptr, 0,
                                          plc, kFrameSamples, 0);
                if (n > 0) PushPcm(ch, plc, n, flags);
            }
        } else if (gap > kMaxPlcFrames) {
            opus_decoder_ctl(static_cast<OpusDecoder*>(ch.decoder), OPUS_RESET_STATE);
        }
    }
    ch.lastSeq = seq;

    int16_t pcm[kFrameSamples];
    const int n = opus_decode(static_cast<OpusDecoder*>(ch.decoder), f.opus, f.opusLen,
                              pcm, kFrameSamples, 0);
    if (n <= 0) return;
    PushPcm(ch, pcm, n, flags);

    ch.whispering.store((f.flags & coop::net::kVoiceFlagWhisper) != 0,
                        std::memory_order_relaxed);
    ch.lastFrameMs.store(NowMs(), std::memory_order_relaxed);
}

float Playback::LevelOf(int channel) const {
    if (!InRange(channel) || NowMs() - channels_[channel].powerMs > 100) return 0.0f;
    float sum = 0.0f;
    for (const float p : channels_[channel].power) sum += p;
    return std::sqrt(sum / 5.0f);
}

void Playback::DropHeld(int channel) {
    if (!InRange(channel)) return;
    channels_[channel].bufCount = 0;
    channels_[channel].flushing = false;
}

void Playback::PlayLocal(int channel, const int16_t* samples, int count) {
    if (!InRange(channel) || !running_ || !samples || count <= 0) return;
    channels_[channel].radio.store(true, std::memory_order_relaxed);
    PushPcm(channels_[channel], samples, count, coop::net::kVoiceFlagRadio);
}

void Playback::EndLocal(int channel) {
    if (InRange(channel) && running_ && throughGame_) coop::voice::engine_play::OnStop(channel);
}

void Playback::FeedGhost(const int16_t* samples, int count) {
    if (!running_) return;
    Channel& ch = channels_[kGhostChannel];
    ch.radio.store(true, std::memory_order_relaxed);
    PushPcm(ch, samples, count, coop::net::kVoiceFlagRadio);
    ch.lastFrameMs.store(NowMs(), std::memory_order_relaxed);
}

void Playback::PushPcm(Channel& ch, const int16_t* samples, int count, uint8_t flags) {
    // The one seam where decoded audio leaves for an output: the game's own sound (voice.through_game) or the device's rings. The
    // frame's flags go with it: the engine voice's mode is decided by them, on this frame, not on the one before.
    ++((flags & coop::net::kVoiceFlagRadio) != 0 ? ch.counts.radioFrames : ch.counts.otherFrames);
    double square = 0.0;
    for (int i = 0; i < count; ++i) square += static_cast<double>(samples[i]) * samples[i];
    ch.power[ch.powerAt++ % 5] = static_cast<float>(square / count / (32768.0 * 32768.0));
    ch.powerMs = NowMs();
    const int channel = static_cast<int>(&ch - channels_);
    if (IsMouth(channel) && streamed_[channel]) {   // a stream: the toy says what the mouth does, as a normal voice
        Channel& toy = channels_[ToyOf(channel)];
        toy.whispering.store((flags & coop::net::kVoiceFlagWhisper) != 0, std::memory_order_relaxed);
        toy.lastFrameMs.store(NowMs(), std::memory_order_relaxed);
        PushPcm(toy, samples, count, static_cast<uint8_t>(flags & ~coop::net::kVoiceFlagRadio));
    }
    if (throughGame_) {
        coop::voice::engine_play::Feed(*this, channel, samples, count, flags);
        return;
    }
    const uint64_t write = ch.ringWrite.load(std::memory_order_relaxed);
    const uint64_t read = ch.ringRead.load(std::memory_order_acquire);
    const uint64_t free = Channel::kRingSamples - (write - read);
    if (static_cast<uint64_t>(count) > free) return;  // overrun: drop (jitter-buffer-grade loss)
    for (int i = 0; i < count; ++i)
        ch.ring[(write + i) % Channel::kRingSamples] = samples[i];
    ch.ringWrite.store(write + count, std::memory_order_release);
    // Prebuffer: start the mixer only once ~100 ms is queued (SVC's silence
    // pre-fill equivalent -- absorbs network jitter without mid-word gaps).
    if (!ch.primed.load(std::memory_order_relaxed) &&
        (write + count - read) >= static_cast<uint64_t>(prebufferFrames_ * kFrameSamples)) {
        ch.primed.store(true, std::memory_order_release);
    }
}

// ---- the mixer (miniaudio callback thread) ----

void Playback::MixOutput(float* out, uint32_t frameCount) {
    std::memset(out, 0, sizeof(float) * 2 * frameCount);
    const float lx = listenerX_.load(std::memory_order_relaxed);
    const float ly = listenerY_.load(std::memory_order_relaxed);
    const float lz = listenerZ_.load(std::memory_order_relaxed);
    const float yawRad = listenerYaw_.load(std::memory_order_relaxed) * kPi / 180.0f;
    const float master = masterVolume_.load(std::memory_order_relaxed);
    // The session's range (0 = unlimited), read once per block; never resolved here.
    const float range = distanceCm_.load(std::memory_order_relaxed);
    const bool walls = Walls();

    for (int channel = 0; channel < kChannels; ++channel) {
        Channel& ch = channels_[channel];
        if (!ch.primed.load(std::memory_order_acquire)) {
            ch.fxOn = false;   // whoever speaks here next starts anew, not from the last one's gains
            ch.gainSet = false;
            continue;
        }
        const uint64_t write = ch.ringWrite.load(std::memory_order_acquire);
        const uint64_t read = ch.ringRead.load(std::memory_order_relaxed);
        const uint64_t avail = write - read;
        if (avail == 0) {
            // Underrun: re-prebuffer before this channel speaks again.
            ch.primed.store(false, std::memory_order_release);
            ch.fxOn = false;   // a radio voice that comes back is a new transmission
            ch.gainSet = false;
            continue;
        }

        // Spatial params once per callback block (~10 ms). A voice over the radio is heard by everyone at one level (the master
        // and per-player volumes), from no side: the speaker's position is not read.
        float gainL = 1.0f, gainR = 1.0f;
        const bool radio = ch.radio.load(std::memory_order_relaxed);
        float cutoffHz = 0.0f;   // 0 = no wall is asked about
        if (!radio && ch.posValid.load(std::memory_order_relaxed)) {
            const float dx = ch.posX.load(std::memory_order_relaxed) - lx;
            const float dy = ch.posY.load(std::memory_order_relaxed) - ly;
            const float dz = ch.posZ.load(std::memory_order_relaxed) - lz;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float obstruction = ch.obstruction.load(std::memory_order_relaxed);
            const float g = DistanceGain(dist, dz, range, ch.whispering.load(std::memory_order_relaxed), walls) * WallGain(obstruction);
            PanGains(dx, dy, dz, yawRad, gainL, gainR);
            gainL *= g;
            gainR *= g;
            cutoffHz = WallCutoffHz(obstruction);
        } else if (IsToy(channel) && !ch.posValid.load(std::memory_order_relaxed)) {
            gainL = gainR = 0.0f;   // a toy not placed yet is never heard from nowhere
        }
        const float vol = master * VolumeOfPerson(channel);
        gainL *= vol;
        gainR *= vol;

        const uint32_t take =
            avail < frameCount ? static_cast<uint32_t>(avail) : frameCount;
        // A radio voice goes through the radio's sound with its static under it; a proximity voice as it came.
        if (!radio) {
            ch.fxOn = false;
        } else if (!ch.fxOn) {
            ch.fx.Start(static_cast<uint32_t>(read) * 2654435761u + static_cast<uint32_t>(channel), ch.loss.load(std::memory_order_relaxed));
            ch.fxOn = true;
        } else {
            ch.fx.SetLoss(ch.loss.load(std::memory_order_relaxed));
        }
        const float hiss = radio && !Hushed() ? kRadioStatic * vol : 0.0f;
        // The gains glide over the block from where the last one left them: a step at each block's edge is heard as a crackle when a
        // player turns. A voice that starts takes its gains at once.
        if (!ch.gainSet) {
            ch.gainL = gainL;
            ch.gainR = gainR;
            ch.wall.Reset();
            ch.gainSet = true;
        }
        const float stepL = (gainL - ch.gainL) / static_cast<float>(take);
        const float stepR = (gainR - ch.gainR) / static_cast<float>(take);
        constexpr uint32_t kChunk = 256;
        float voice[kChunk], noise[kChunk];
        for (uint32_t at = 0; at < take; at += kChunk) {
            const uint32_t n = std::min(kChunk, take - at);
            for (uint32_t i = 0; i < n; ++i) {
                voice[i] = static_cast<float>(ch.ring[(read + at + i) % Channel::kRingSamples]) / 32768.0f;
                noise[i] = 0.0f;
                if (radio) voice[i] = ch.fx.Process(voice[i], noise[i]);
            }
            if (cutoffHz > 0.0f) ch.wall.Process(voice, static_cast<int>(n), cutoffHz);
            for (uint32_t i = 0; i < n; ++i) {
                ch.gainL += stepL;
                ch.gainR += stepR;
                out[2 * (at + i) + 0] += voice[i] * ch.gainL + noise[i] * hiss;
                out[2 * (at + i) + 1] += voice[i] * ch.gainR + noise[i] * hiss;
            }
        }
        ch.gainL = gainL;
        ch.gainR = gainR;
        ch.ringRead.store(read + take, std::memory_order_release);
        // (take < frameCount leaves silence for the tail -- the underrun
        // re-prime triggers on the next callback when avail hits 0.)
    }

    // Soft clip.
    const uint32_t n = 2 * frameCount;
    for (uint32_t i = 0; i < n; ++i) {
        if (out[i] > 1.0f) out[i] = 1.0f;
        else if (out[i] < -1.0f) out[i] = -1.0f;
    }
}

std::vector<std::string> Playback::EnumerateDevices() {
    std::vector<std::string> names;
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return names;
    ma_device_info* outs = nullptr;
    ma_uint32 outCount = 0;
    if (ma_context_get_devices(&ctx, &outs, &outCount, nullptr, nullptr) == MA_SUCCESS) {
        names.reserve(outCount);
        for (ma_uint32 i = 0; i < outCount; ++i) names.emplace_back(outs[i].name);
    }
    ma_context_uninit(&ctx);
    return names;
}

}  // namespace coop::voice
