// coop/voice/voice_engine_play.cpp -- see coop/voice/voice_engine_play.h.

#include "coop/voice/voice_engine_play.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/net/protocol.h"
#include "coop/player/remote_player.h"
#include "coop/voice/radio_fx.h"
#include "coop/voice/toy_stands.h"
#include "coop/voice/voice_gain.h"
#include "coop/voice/voice_playback.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_audio_stream.h"
#include "ue_wrap/world/profile.h"

#include <chrono>
#include <cmath>
#include <string>
#include <vector>

namespace coop::voice::engine_play {
namespace {

namespace ES = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

constexpr int    kRate = 48000;
constexpr int    kFrameSamples = 960;                          // 20 ms: voice_playback's decode size
constexpr int    kPrimeFrames = 5;                             // the 100 ms prime (voice.prebuffer_frames' default)
constexpr int    kSilenceEndSamples = kRate * 3 / 10;          // 300 ms of decoded silence ends a spurt
constexpr double kNoFrameEndMs = 300.0;                        // so do 300 ms with no frame
constexpr int64_t kCapSamples = int64_t{kRate} * 60;           // 60 s of sound in one wave
constexpr float  kSilenceRms = 0.00316f;                       // -50 dBFS RMS, as the capture's default activation threshold
constexpr float  kGainFloor = 0.001f;                          // -60 dB: the engine culls only at exactly zero
constexpr float  kGainLatch = 0.002f;
constexpr wchar_t kHeadSocket[] = L"head";                     // the puppet's head bone (the game attaches to it: mainPlayer.cpp:14329)

double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// Dev knobs of the voice engine drill's reds, latched on first use: no append at all, no floor under the gain, and the multiplier
// held at 1 at every range.
bool FeedOff()  { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_engine_feed_off);  return v; }
bool FloorOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_engine_floor_off); return v; }
bool RadioIgnoresMute() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_radio_ignores_mute); return v; }
bool ClassOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_class_off); return v; }
bool ClassUi() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_class_ui); return v; }
bool ReverbOn() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_reverb_on); return v; }
bool GainOff()  { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_engine_gain_off);  return v; }

struct Voice {
    bool open = false, attached = false, primed = false, lostLogged = false;
    bool radio = false;   // the spurt's mode, fixed at its open: radio (2D, through fx) or positional
    RadioFx fx;           // the radio's sound for this speaker, started at each radio spurt's open
    WallFilter wall;      // the low-pass of what stands between, over a positional spurt's samples
    ue_wrap::GcPin wave;
    ue_wrap::CachedObjRef comp, actor;
    std::vector<float> prime;
    int primeFrames = 0;
    int64_t silentSamples = 0, spurtSamples = 0;
    float lastGain = -1.f;
    double lastFrameMs = 0;
    uint32_t spurtsOpened = 0, spurtsClosed = 0;
    uint64_t framesAppended = 0, radioFrames = 0;
    uint64_t spurtFrames = 0;
    double firstFrameMs = 0;
};
Voice g_voices[kChannels];

// A channel as the log names it: "slot N" for a mouth, "toy of slot N" for a toy.
const char* Whose(int channel) { return IsToy(channel) ? "toy of " : ""; }

// A component that has ended its spurt and plays out its backlog: the engine stops it when the wave has played everything appended
// (SetStopSoundOnPlaybackFinish), and its auto-destroy ends it; the wave stays pinned until then.
struct Drain {
    ue_wrap::GcPin wave;
    ue_wrap::CachedObjRef comp;
    double endedAtMs = 0;
};
std::vector<Drain> g_drains;

float RmsOf(const int16_t* s, int n) {
    double sum = 0.0;
    for (int i = 0; i < n; ++i) sum += static_cast<double>(s[i]) * s[i];
    return n > 0 ? static_cast<float>(std::sqrt(sum / n) / 32768.0) : 0.f;
}

// What the spurt attaches to, or null when there is nothing: a mouth's puppet mesh (heard in 2D without one), a toy
// channel's toy (not heard at all without one).
void* AttachTargetOf(int channel, void*& actorOut) {
    actorOut = nullptr;
    if (IsToy(channel)) {
        actorOut = coop::voice::toy::stands::ActorOf(PersonOf(channel));
        return actorOut ? ue_wrap::engine::RootComponentOf(actorOut) : nullptr;
    }
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(PersonOf(channel)));
    void* const actor = rp ? rp->GetActor() : nullptr;
    if (!actor || !R::IsLive(actor)) return nullptr;
    // A body fall hides the skin mesh and simulates the puppet's own Mesh, whose head is where the speaker is.
    void* mesh = rp->OwnFallenMesh();
    if (!mesh) mesh = ue_wrap::puppet::GetSkeletalMeshComponent(actor);
    if (!mesh || !R::IsLive(mesh)) return nullptr;
    actorOut = actor;
    return mesh;
}

// The volume multiplier of a speaker now: voice_playback's gain (the shared distance gain, the master and per-player volumes) times the
// game's own Master volume, which reaches no sound of our class by itself; floored.
// An attached speaker whose position has not been snapshotted yet is held at the floor (the next tick has it) rather than at full volume.
float GainNow(const Playback& playback, int channel, bool attached, bool radio) {
    if (GainOff()) return 1.0f;
    float g = 0.f;
    const bool positioned = playback.ChannelGain(channel, attached, g);
    if (attached && !positioned) g = 0.f;
    if (radio && RadioIgnoresMute()) g = playback.MasterVolume();   // the red: the radio skips the per-player volume, a mute with it
    float gameMaster = 1.f;
    if (ue_wrap::profile::ReadSettingsMasterVolume(gameMaster) && gameMaster >= 0.f && gameMaster <= 1.f) g *= gameMaster;
    if (!FloorOff() && g < kGainFloor) g = kGainFloor;
    return g;
}

void AppendFloats(Voice& v, const float* samples, int count) {
    if (FeedOff() || count <= 0) return;
    if (ES::AppendStreamingWavePcm(v.wave.Raw(), samples, count * static_cast<int>(sizeof(float)), ES::RawPcmFormat::Float32, kRate, 1)) {
        const uint64_t frames = static_cast<uint64_t>((count + kFrameSamples - 1) / kFrameSamples);
        v.framesAppended += frames;
        if (v.radio) v.radioFrames += frames;
        v.spurtFrames += frames;
    }
}

void FlushPrime(Voice& v) {
    if (v.primed) return;
    v.primed = true;
    AppendFloats(v, v.prime.data(), static_cast<int>(v.prime.size()));
    v.prime.clear();
}

// Ends a spurt: its unprimed frames are played, then the wave is told to stop the sound when it has played what it was fed, its
// component goes to the drain list and its wave stays pinned until the component is gone. `drain` false: stopped at once.
void EndSpurt(int channel, bool drain) {
    Voice& v = g_voices[channel];
    if (!v.open) return;
    FlushPrime(v);
    v.open = false;
    ++v.spurtsClosed;
    UE_LOGI("voice_engine: %sslot %d spurt %u ended (%llu frames appended in all, component %s)", Whose(channel), PersonOf(channel),
            v.spurtsClosed, static_cast<unsigned long long>(v.framesAppended), v.comp.Alive() ? "alive" : "gone");
    if (drain && v.comp.Alive() && ES::SetStreamingWaveStopOnPlaybackFinish(v.wave.Raw(), true)) {
        Drain d;
        d.wave = std::move(v.wave);
        d.comp = v.comp;
        d.endedAtMs = NowMs();
        g_drains.push_back(std::move(d));
    } else {
        if (drain && v.comp.Alive())
            UE_LOGW("voice_engine: %sslot %d: the stop-on-finish call did not dispatch; the spurt is stopped at once", Whose(channel),
                    PersonOf(channel));
        if (void* c = v.comp.Get()) ES::AudioComponentStop(c);
        v.wave.Release();
    }
    v.comp.Reset();
    v.actor.Reset();
    v.prime.clear();
}

// Voice goes in the game's own cl_master sound class. A streaming wave carries none, and the engine's default is one the game all but
// silences indoors (a radio by the base's bed read 0.4% of one at the gate). Under cl_ui a player who turns the game's interface sounds down
// would lose every voice with them; no slider of the game sets cl_master, and the gain takes its Master volume (GainNow). A blast close by
// muffles this class for some seconds, and voices with it, as every sound of the game. Looked up at a spurt's open until found, then kept.
void SetVoiceClass(void* wave) {
    static ue_wrap::CachedObjRef s_class;
    static bool s_said = false;
    if (ClassOff()) return;
    if (!s_class.Get())
        if (void* const c = R::FindObject(ClassUi() ? L"cl_ui" : L"cl_master", L"SoundClass")) s_class.Set(c);
    void* const c = s_class.Get();
    if ((!c || !ES::SetSoundWaveClass(wave, c)) && !s_said) {
        s_said = true;
        UE_LOGW("voice_engine: %s: a spurt keeps the engine's default sound class", c ? "the wave has no SoundClassObject" : "the game's sound class for voices is not loaded yet");
    }
}

// A radio spurt is never attached: no puppet is looked for, and the 2D component's gain is the master and per-player volumes alone.
bool OpenSpurt(const Playback& playback, int channel, double now, bool radio) {
    Voice& v = g_voices[channel];
    void* actor = nullptr;
    void* const mesh = radio ? nullptr : AttachTargetOf(channel, actor);
    if (IsToy(channel) && !mesh) return false;   // a toy's voice is never heard in 2D
    void* const wave = ES::CreateStreamingSoundWave();
    if (!wave) {
        UE_LOGW("voice_engine: %sslot %d: CreateStreamingSoundWave returned null", Whose(channel), PersonOf(channel));
        return false;
    }
    v.wave.Pin(wave);
    SetVoiceClass(wave);
    ES::SetStreamingWaveShape(wave, kRate, 1);
    const float gain = GainNow(playback, channel, mesh != nullptr, radio);
    ES::SpawnSoundStage stage = ES::SpawnSoundStage::Spawned;
    void* comp = nullptr;
    if (mesh) {
        comp = ES::SpawnSoundAttached(wave, mesh, IsToy(channel) ? nullptr : kHeadSocket, gain, 1.f, true, true, &stage);
        if (comp) {
            // The engine's panning on and its distance term off, and the falloff the engine would use left at the session's range (unused with
            // the term off). The component takes the override at its next Play: it was started by the spawn, so it is stopped and played once.
            ES::AttenuationOverride cfg;
            cfg.attenuate = false;
            cfg.spatialize = true;
            // No reverb: the game's outdoor one returns a sound after 0.3 s at half its strength, and its rooms have theirs, so the voice
            // of a player at your side came back as an echo. The radio (2D) has none either.
            cfg.reverbSend = ReverbOn();
            cfg.omniRadiusCm = kNearFieldCm;   // no side to a voice this near: it would jump between the ears
            cfg.falloffCm = playback.DistanceCm() > 0.f ? playback.DistanceCm() : DefaultRangeCm();
            const bool set = ES::SetAudioComponentAttenuationOverride(comp, cfg, nullptr);
            ES::AudioComponentStop(comp);
            if (ES::AudioComponentPlayState(comp) != ES::AudioPlayState::Playing) ES::AudioComponentPlay(comp, 0.f);   // a Play on a Playing one stops it
            if (!set)
                UE_LOGW("voice_engine: %sslot %d: the attenuation override did not resolve whole; the engine's own distance term or reverb may be on",
                        Whose(channel), PersonOf(channel));
        }
    } else if (void* const world = coop::players::Registry::Get().Local()) {
        comp = ES::SpawnSound2D(world, wave, gain, 1.f, true, &stage);
    }
    if (!comp) {
        UE_LOGW("voice_engine: %sslot %d: no component (spawn stage %d)", Whose(channel), PersonOf(channel), static_cast<int>(stage));
        v.wave.Release();
        return false;
    }
    v.comp.Set(comp);
    if (actor) v.actor.Set(actor);
    // The first gain is set before the first append: a far speaker is not at full volume for its prime.
    ue_wrap::component_calls::SetVolumeMultiplier(comp, gain);
    v.lastGain = gain;
    v.open = true;
    v.lostLogged = false;
    v.radio = radio;
    v.wall.Reset();
    if (radio) v.fx.Start(static_cast<uint32_t>(now) * 2654435761u + static_cast<uint32_t>(channel), playback.RadioLoss(channel));
    v.attached = mesh != nullptr;
    v.primed = false;
    v.primeFrames = 0;
    v.prime.clear();
    v.prime.reserve(static_cast<size_t>(kPrimeFrames) * kFrameSamples);
    v.silentSamples = 0;
    v.spurtSamples = 0;
    v.spurtFrames = 0;
    v.firstFrameMs = now;
    v.lastFrameMs = now;
    ++v.spurtsOpened;
    UE_LOGI("voice_engine: %sslot %d spurt %u opened (%s%s, gain %.3f)", Whose(channel), PersonOf(channel), v.spurtsOpened,
            radio ? "radio, " : "", !v.attached ? "2D" : IsToy(channel) ? "on the toy" : "attached to the puppet's head", gain);
    return true;
}


}  // namespace

void Feed(const Playback& playback, int channel, const int16_t* samples, int count, uint8_t flags) {
    if (!InRange(channel) || !samples || count <= 0) return;
    Voice& v = g_voices[channel];
    const double now = NowMs();
    // The silence is read from the raw samples: the radio's static under a silent voice would otherwise hold its spurt open.
    const bool silent = RmsOf(samples, count) < kSilenceRms;
    const bool radio = (flags & coop::net::kVoiceFlagRadio) != 0;
    // A non-silent frame of the other mode ends the spurt (a silent one belongs to whichever is open, and opens none).
    if (v.open && !silent && v.radio != radio) EndSpurt(channel, true);
    if (!v.open) {
        if (silent) return;   // a spurt opens on sound: the tail of a hangover is not one
        if (!OpenSpurt(playback, channel, now, radio)) return;
    }
    v.lastFrameMs = now;
    v.silentSamples = silent ? v.silentSamples + count : 0;
    v.spurtSamples += count;
    if (v.radio) v.fx.SetLoss(playback.RadioLoss(channel));

    const float cutoffHz = v.attached ? playback.ChannelCutoffHz(channel) : 0.f;
    float chunk[kFrameSamples];
    for (int at = 0; at < count; at += kFrameSamples) {
        const int n = count - at < kFrameSamples ? count - at : kFrameSamples;
        for (int i = 0; i < n; ++i) {
            float s = static_cast<float>(samples[at + i]) / 32768.0f;
            if (v.radio) {
                float noise = 0.0f;
                s = v.fx.Process(s, noise);
                if (!playback.Hushed()) s += noise * kRadioStatic;
            }
            chunk[i] = s;
        }
        if (cutoffHz > 0.f) v.wall.Process(chunk, n, cutoffHz);
        if (v.primed) {
            AppendFloats(v, chunk, n);
        } else {
            v.prime.insert(v.prime.end(), chunk, chunk + n);
            if (++v.primeFrames >= kPrimeFrames) FlushPrime(v);
        }
    }
    if (v.silentSamples >= kSilenceEndSamples || v.spurtSamples >= kCapSamples) EndSpurt(channel, true);
}

void OnStop(int channel) {
    if (!InRange(channel)) return;
    EndSpurt(channel, true);
}

void Tick(const Playback& playback) {
    const double now = NowMs();
    for (int channel = 0; channel < kChannels; ++channel) {
        Voice& v = g_voices[channel];
        if (!v.open) continue;
        // No frame for 300 ms: checked here, after the drain, against the clock of the last frame DECODED, so a tick that was late
        // does not end a burst whose frames are in the inbox it just drained.
        if (now - v.lastFrameMs >= kNoFrameEndMs) {
            EndSpurt(channel, true);
            continue;
        }
        // The puppet: its end ends an attached spurt (the component goes with the actor); one's birth ends a 2D spurt, and the next frame
        // opens attached. A radio spurt is 2D by its mode, whether a puppet exists or not: the rule is for the positional ones.
        if (!v.radio) {
            void* actor = nullptr;
            const bool hasPuppet = AttachTargetOf(channel, actor) != nullptr;
            if (v.attached ? !(hasPuppet && v.actor.Is(actor) && v.actor.Alive()) : hasPuppet) {
                EndSpurt(channel, true);
                continue;
            }
        }
        void* const comp = v.comp.Get();
        if (!comp) {   // the engine destroyed it (a sound it culled auto-destroys): the spurt runs on silently (see the header)
            if (!v.lostLogged) {
                v.lostLogged = true;
                UE_LOGI("voice_engine: %sslot %d: the engine ended the spurt's component (gain was %.4f)", Whose(channel),
                        PersonOf(channel), v.lastGain);
            }
            continue;
        }
        const float gain = GainNow(playback, channel, v.attached, v.radio);
        if (std::fabs(gain - v.lastGain) >= kGainLatch && ue_wrap::component_calls::SetVolumeMultiplier(comp, gain)) v.lastGain = gain;
    }
    // The engine ends a drained component itself (the wave played what it was fed, the stop-on-finish switch, then the auto-destroy).
    // The wave's OnAudioPlaybackFinished (RuntimeAudioImporter.hpp:66) is a dynamic delegate and this tree has no object of its own that
    // could receive one, so the component's end is read off its object-array slot: CachedObjRef::Alive makes no engine call and
    // never touches the object's memory.
    for (size_t i = 0; i < g_drains.size();) {
        Drain& d = g_drains[i];
        if (d.comp.Alive()) { ++i; continue; }
        UE_LOGI("voice_engine: a component played out and ended %.0f ms after its spurt", now - d.endedAtMs);
        d.wave.Release();
        g_drains[i] = std::move(g_drains.back());
        g_drains.pop_back();
    }
}

void EndChannel(int channel) {
    if (!InRange(channel)) return;
    EndSpurt(channel, false);
}

void EndAll() {
    for (int channel = 0; channel < kChannels; ++channel) EndSpurt(channel, false);
    for (Drain& d : g_drains) {
        if (void* c = d.comp.Get()) {
            UE_LOGI("voice_engine: a component was cut short while playing out, %.0f ms after its spurt", NowMs() - d.endedAtMs);
            ES::AudioComponentStop(c);
        }
        d.wave.Release();
    }
    g_drains.clear();
}

ChannelStatus StatusOf(int channel) {
    ChannelStatus s;
    if (!InRange(channel)) return s;
    const Voice& v = g_voices[channel];
    s.open = v.open;
    s.attached = v.attached;
    s.componentAlive = v.open && v.comp.Alive();
    s.radioSpurt = v.radio;
    s.spurtsOpened = v.spurtsOpened;
    s.spurtsClosed = v.spurtsClosed;
    s.framesAppended = v.framesAppended;
    s.radioFrames = v.radioFrames;
    s.spurtFrames = v.spurtFrames;
    s.firstFrameMs = v.firstFrameMs;
    s.gain = v.lastGain;
    return s;
}

}  // namespace coop::voice::engine_play
