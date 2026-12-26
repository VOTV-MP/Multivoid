// coop/voice/voice_chat.cpp -- see coop/voice/voice_chat.h.

#include "coop/voice/voice_chat.h"

#include "coop/input/key_token.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"  // Active: the join's cover is up
#include "coop/voice/jam.h"
#include "coop/voice/voice_capture.h"
#include "coop/voice/voice_engine_play.h"
#include "coop/voice/voice_keys.h"
#include "coop/voice/voice_playback.h"
#include "coop/voice/walkie.h"

#include "coop/config/config.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"

#include "l10n/l10n.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>

namespace coop::voice_chat {
namespace {

namespace CFG = coop::config;
using coop::input::key_token::KeyOfToken;
using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

coop::voice::Capture g_capture;
coop::voice::Playback g_playback;

// Game thread only, as every reader and writer of the two.
bool g_enabled = false;
bool g_started = false;  // devices opened this session
// Install's OWN idempotency latch, separate from g_started on purpose. g_started means
// "the capture/playback devices are open" and the module's answers depend on that meaning
// (Enabled(), LocalHudIcon() and the rest below), so it cannot
// double as "Install has already decided". It never could: with voice.enabled=0 Install
// returned BEFORE setting g_started, so every tick of subsystems::Install re-entered the
// whole body -- re-resolving the config, clearing every peer's WireState, resetting
// g_sendSeq, and printing "voice_chat: disabled" dozens of times a second -- the most
// frequent line in a client log.
bool g_installed = false;
bool g_loopback = false;
uint32_t g_sendSeq = 0;

// Display-only per-slot wire state (VoiceState).
struct WireState {
    bool micMuted = false;
    bool voiceDisabled = false;
    bool known = false;
};
WireState g_peerState[coop::net::kMaxPeers];

// Our last-broadcast state (edge detector).
bool g_sentMuted = false;
bool g_sentDisabled = false;
bool g_sentOnce = false;
// The own row's mic word follows these three, told whether or not a link is up: a host with nobody joined toggles its mute key
// with the page open and sees the word change. The wire send keeps its own edge above.
bool g_toldMuted = false;
bool g_toldDisabled = false;
bool g_toldOpen = false;

// The open Players page's observer of a slot's mic state, and the talking and whispering flags it was
// last told, so Tick can tell the edge. Game thread only.
void (*g_micObserver)(int slot) = nullptr;
bool g_lastTalking[coop::net::kMaxPeers] = {};
bool g_lastWhispering[coop::net::kMaxPeers] = {};

void NotifyMic(int slot) {
    if (g_micObserver && slot >= 0 && slot < coop::net::kMaxPeers) g_micObserver(slot);
}

// The local player's own row: its mic word reads Muted(), Enabled() and MicrophoneOpen(), which no wire message carries.
void NotifyLocalMic() {
    const uint8_t local = coop::players::Registry::Get().LocalPeerId();
    if (local != coop::players::kPeerIdUnknown) NotifyMic(local);
}

// The talking edge: a peer stops being heard 250 ms after its last frame, which nothing announces, so
// this is the one poll of the observer (16 slots, only while an observer is set).
void PollTalkingEdges() {
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        bool whisper = false;
        const bool talking = g_playback.IsTalking(slot, &whisper);
        if (talking == g_lastTalking[slot] && whisper == g_lastWhispering[slot]) continue;
        g_lastTalking[slot] = talking;
        g_lastWhispering[slot] = whisper;
        NotifyMic(slot);
    }
}

bool g_captureOk = false;
bool g_playbackOk = false;
bool g_drillNoMic = false;      // [dev] DrillNoMicrophone
bool g_noMicSaid = false;       // once per run of the game: a player with no microphone knows it after the first line
bool g_noOutputSaid = false;    // once per run of the game, the same for a sound output that did not open
std::atomic<bool> g_restartRequested{false};
// voice.through_game changed (its subscriber raises it); the next Tick in a session switches the output on the game thread.
std::atomic<bool> g_throughGameChanged{false};
// Device reopens Tick has performed since boot; any thread reads it (the settings drill's readiness).
std::atomic<uint32_t> g_reopens{0};

// The typed registry reads own the env twin and the garbage-to-default rule. A hand-rolled
// pair took any non-"0" env as true and atof'd garbage to 0.0, so voice.volume=abc meant
// SILENCE.

void SendLocalState(coop::net::Session* s) {
    coop::net::VoiceStatePayload p{};
    p.micMuted = g_capture.Muted() ? 1 : 0;
    p.voiceDisabled = g_enabled ? 0 : 1;
    s->SendReliable(coop::net::ReliableKind::VoiceState, &p, sizeof(p));
    g_sentMuted = p.micMuted != 0;
    g_sentDisabled = p.voiceDisabled != 0;
    g_sentOnce = true;
}

// A taken press of the mute key (coop/voice/voice_keys): it acts in a running session with voice on.
void ToggleMuteByKey() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || !g_started || !g_enabled) return;
    g_capture.SetMuted(!g_capture.Muted());
}

// Open (or reopen) both devices from the current voice.* config. Game thread
// only -- Install + the device-row restart path.
void StartDevices() {
    coop::voice::CaptureConfig cc;
    // Typed registry reads (arc 2): the env twins (VOTVCOOP_VOICE_MODE /
    // _THRESHOLD_DB / _TEST_TONE / _LOOPBACK -- the autonomous tone smoke's
    // overrides) ride the registry rows inside Resolve*.
    cc.activationMode = CFG::ResolveEnum(coop::config_registry::rows::voice_mode) == "activation";
    cc.radioHold = CFG::ResolveFlag(coop::config_registry::rows::voice_radio_hold);
    cc.radioFlagOff = CFG::ResolveFlag(coop::config_registry::rows::voice_radio_flag_off);
    cc.radioRuleIgnored = CFG::ResolveEnum(coop::config_registry::rows::radio_rule_red) == "mark";
    cc.thresholdDb = CFG::ResolveFloat(coop::config_registry::rows::voice_threshold_db);
    cc.gainDb = CFG::ResolveFloat(coop::config_registry::rows::voice_mic_gain_db);
    cc.device = CFG::ResolveString(coop::config_registry::rows::voice_mic_device);
    cc.testTone = CFG::ResolveFlag(coop::config_registry::rows::voice_test_tone);
    cc.toneHz = static_cast<int>(CFG::ResolveInt(coop::config_registry::rows::voice_engine_tone_hz));
    cc.toneOnMs = static_cast<int>(CFG::ResolveInt(coop::config_registry::rows::voice_engine_tone_on_ms));
    cc.toneOffMs = static_cast<int>(CFG::ResolveInt(coop::config_registry::rows::voice_engine_tone_off_ms));
    coop::voice_keys::SetKeys(PttKey(), WhisperKey(), RadioKey(), MuteKey());
    g_loopback = CFG::ResolveFlag(coop::config_registry::rows::voice_loopback);

    coop::voice::PlaybackConfig pc;
    pc.device = CFG::ResolveString(coop::config_registry::rows::voice_output_device);
    pc.throughGame = CFG::ResolveFlag(coop::config_registry::rows::voice_through_game);
    pc.volume = CFG::ResolveFloat(coop::config_registry::rows::voice_volume);
    // The host's value in a session (the row's session layer); the subscriber below keeps
    // it applied live, so this read is only the initial value.
    pc.distanceCm = CFG::ResolveFloat(coop::config_registry::rows::voice_distance_cm);
    pc.jitterThreshold = static_cast<int>(CFG::ResolveInt(coop::config_registry::rows::voice_jitter_threshold));
    pc.prebufferFrames = static_cast<int>(CFG::ResolveInt(coop::config_registry::rows::voice_prebuffer_frames));

    g_playbackOk = g_playback.Start(pc);
    g_captureOk = !g_drillNoMic && g_capture.Start(cc);
    UE_LOGI("voice_chat: devices (capture=%s playback=%s loopback=%d tone=%d)",
            g_captureOk ? "ok" : "OFF", g_playbackOk ? "ok" : "OFF",
            g_loopback ? 1 : 0, cc.testTone ? 1 : 0);
}

// Each said once the player stands in a world he can see: a joiner has a player long before the join's cover lifts, and a row
// of the hint feed lives 10 s, so one raised behind the screen would be gone unread. Playback fails only on our own output
// device (voice.through_game off).
void SayMissingDevicesOnce() {
    const bool noMic = !g_captureOk && !g_noMicSaid;
    const bool noOutput = !g_playbackOk && !g_noOutputSaid;
    if ((!noMic && !noOutput) || coop::join_progress::Active() || !coop::players::Registry::Get().Local()) return;
    coop::hint_feed::Style style;
    style.level = 1;
    style.keep = coop::hint_feed::Keep::Transient;
    if (noMic) {
        g_noMicSaid = true;
        coop::hint_feed::Say(l10n::T("No microphone found: other players can't hear you."), coop::hint_feed::Kind::Notice, style);
    }
    if (noOutput) {
        g_noOutputSaid = true;
        coop::hint_feed::Say(l10n::T("No sound output found: you can't hear other players' voices."),
                             coop::hint_feed::Kind::Notice, style);
    }
}

// Atomic, any thread; the next Tick in a session reopens both devices.
void RequestDevicesRestart() { g_restartRequested.store(true, std::memory_order_release); }

// The row subscribers (game thread, through the config notifier). Each re-resolves its row.
// The mode and the two device rows change what StartDevices reads, so they reopen the devices;
// outside a session no Tick runs and Install clears the flag, hence "in a session".
void OnVoiceDeviceRowChanged() {
    UE_LOGI("voice_chat: a device row changed (mode=%s); the devices reopen at the next voice tick in a session",
            CFG::ResolveEnum(coop::config_registry::rows::voice_mode).c_str());
    RequestDevicesRestart();
}

// The four keys changed (the Binds screen's rows, the ini): voice_keys reads them live, so a key needs no device reopen.
void OnVoiceKeyRowChanged() {
    if (!g_started) return;   // the next session's StartDevices reads them
    coop::voice_keys::SetKeys(PttKey(), WhisperKey(), RadioKey(), MuteKey());
}

// The setting's own change event: engine calls are game-thread, so it raises a flag the next Tick answers.
void OnVoiceThroughGameRowChanged() {
    UE_LOGI("voice_chat: voice.through_game changed; the output switches at the next voice tick in a session");
    g_throughGameChanged.store(true, std::memory_order_release);
}

// The three slider rows are applied here, to the capture's and the playback's atomics.
void OnVoiceThresholdRowChanged() {
    g_capture.SetThresholdDb(CFG::ResolveFloat(coop::config_registry::rows::voice_threshold_db));
}

void OnVoiceGainRowChanged() {
    g_capture.SetGainDb(CFG::ResolveFloat(coop::config_registry::rows::voice_mic_gain_db));
}

void OnVoiceVolumeRowChanged() {
    g_playback.SetMasterVolume(CFG::ResolveFloat(coop::config_registry::rows::voice_volume));
}

// The range row is the host's in a session (its session layer carries the host's value): its
// subscriber hands the effective value to the mixer's atomic, with no device restart. 0 = unlimited.
void OnVoiceRangeRowChanged() {
    const float cm = CFG::ResolveFloat(coop::config_registry::rows::voice_distance_cm);
    g_playback.SetDistanceCm(cm);
    if (cm > 0.0f)
        UE_LOGI("voice_chat: range %.0f cm (vertical fade %.0f cm)", cm,
                cm * coop::voice::kVerticalFadeRatio);
    else
        UE_LOGI("voice_chat: range unlimited (whisper %.0f cm)",
                coop::voice::DefaultRangeCm() * 0.5f);
}

// Who the radio reaches, applied at both ends this process has: its capture stops marking, its playback hears a marked voice as a
// plain one, and a host's relay (coop/net/radio_relay) clears the mark a frame still carries. The server rules voice.radio_reach_all
// and voice.radio_walkie decide it with the world (coop/voice/walkie). The rows' subscribers and the walkie's edge are its writers: a
// host's session layer tells every server row as it begins (config_session.cpp, SessionLayerBegin), which may run before the
// transport does, so the relay takes the value whatever the session's state. A client's relay is never asked.
void ApplyRadioReach() {
    namespace WK = coop::voice::walkie;
    const bool all = CFG::ResolveFlag(coop::config_registry::rows::voice_radio_reach_all);
    g_capture.SetRadioReaches(all && WK::Works());
    g_capture.SetOnAir(all && WK::OnAir());
    static const bool sHearsAll = CFG::ResolveEnum(coop::config_registry::rows::walkie_pair_drill) == "red";  // [dev] the red
    g_playback.SetRadioHeard(WK::Works() || sHearsAll, WK::Needed() && !sHearsAll);
    const std::string red = CFG::ResolveEnum(coop::config_registry::rows::radio_rule_red);
    auto& relay = g_session.load(std::memory_order_acquire)->RadioRelayState();
    relay.SetKeepsFlag(red == "keep");
    relay.SetJamClears(WK::Needed());
    if (red != "relay") relay.SetReachAll(all && WK::TowerWorks());  // [dev] the red: the relay is never told
}

void OnVoiceRadioReachRowChanged() {
    ApplyRadioReach();
    UE_LOGI("voice_chat: the radio key reaches %s",
            CFG::ResolveFlag(coop::config_registry::rows::voice_radio_reach_all) ? "everyone" : "as far as the voice range");
}

void OnVoiceWalkieRowChanged() {
    const bool needed = CFG::ResolveFlag(coop::config_registry::rows::voice_radio_walkie);
    coop::voice::walkie::SetRule(needed);
    ApplyRadioReach();
    UE_LOGI("voice_chat: the radio needs %s", needed ? "a walkie-talkie and the radio tower" : "nothing");
}

}  // namespace

// The voice keys as the config rows say now. Push to talk cannot be without a key: a value that names none, empty or not,
// is the default, G (X clashes with the game's own binds).
int PttKey() {
    const int key = KeyOfToken(CFG::ResolveString(coop::config_registry::rows::voice_ptt_key));
    return key != 0 ? key : 'G';
}
int RadioKey() { return KeyOfToken(CFG::ResolveString(coop::config_registry::rows::voice_radio_ptt_key)); }
int WhisperKey() { return KeyOfToken(CFG::ResolveString(coop::config_registry::rows::voice_whisper_key)); }
int MuteKey() { return KeyOfToken(CFG::ResolveString(coop::config_registry::rows::voice_mute_key)); }

void SubscribeRows(coop::net::Session& session) {
    g_session.store(&session, std::memory_order_release);
    CFG::Subscribe(::coop::config_registry::rows::voice_mode, &OnVoiceDeviceRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_mic_device, &OnVoiceDeviceRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_output_device, &OnVoiceDeviceRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_ptt_key, &OnVoiceKeyRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_radio_ptt_key, &OnVoiceKeyRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_whisper_key, &OnVoiceKeyRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_mute_key, &OnVoiceKeyRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_through_game, &OnVoiceThroughGameRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_threshold_db, &OnVoiceThresholdRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_mic_gain_db, &OnVoiceGainRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_volume, &OnVoiceVolumeRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_distance_cm, &OnVoiceRangeRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_radio_reach_all, &OnVoiceRadioReachRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_radio_walkie, &OnVoiceWalkieRowChanged);
    coop::voice::walkie::SetRule(CFG::ResolveFlag(coop::config_registry::rows::voice_radio_walkie));
}

void Install(coop::net::Session* session) {
    // The radios' jam is the host's session's, whether or not this host's own voice is on: it drops the others' radio frames.
    coop::voice::jam::Install(session);
    // So is the tower's state on a host, for the same reason.
    if (coop::voice::walkie::Tick()) ApplyRadioReach();
    // Everything below is session-START work and runs exactly once, whichever way the enabled decision goes.
    if (g_installed) return;
    g_installed = true;

    g_enabled = CFG::ResolveFlag(coop::config_registry::rows::voice_enabled);
    for (auto& st : g_peerState) st = WireState{};
    g_sendSeq = 0;
    g_sentOnce = false;

    if (!g_enabled) {
        UE_LOGI("voice_chat: disabled (voice.enabled=0)");
        return;
    }
    // A device row set before the session would queue a reopen that the first Tick runs right
    // after this open of the same devices.
    g_restartRequested.store(false, std::memory_order_release);
    g_throughGameChanged.store(false, std::memory_order_release);
    coop::voice_keys::SetMuteToggle(&ToggleMuteByKey);
    StartDevices();
    g_started = true;
}

void Tick() {
    // Before the early return: a peer's talking flag falls on a clock whatever this process's own voice does.
    if (g_micObserver) PollTalkingEdges();
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || !g_started || !g_enabled) return;

    // Device-row reopen (a row subscriber raised the flag).
    if (g_restartRequested.exchange(false, std::memory_order_acq_rel)) {
        g_capture.Stop();
        g_playback.Stop();
        StartDevices();
        g_reopens.fetch_add(1);
    }
    // The output switch: every open voice ends and the next spurt opens on the new path. A device reopen above already read the row.
    if (g_throughGameChanged.exchange(false, std::memory_order_acq_rel))
        g_playbackOk = g_playback.SetThroughGame(CFG::ResolveFlag(coop::config_registry::rows::voice_through_game));

    // Tone mode synthesizes on the game thread.
    g_capture.TickTone();

    auto& reg = coop::players::Registry::Get();
    const uint8_t localSlot = reg.LocalPeerId();

    // Outbound: drain encoded frames, stamp the voice seq, send (+loopback).
    coop::voice::EncodedFrame ef;
    while (g_capture.PopFrame(ef)) {
        coop::net::VoiceFramePayload f{};
        f.flags = ef.flags;
        f.opusLen = ef.len;
        f.seq = g_sendSeq++;
        if (ef.len) std::memcpy(f.opus, ef.opus, ef.len);
        if (s->connected()) s->SendVoiceFrame(f);
        if (g_loopback)
            g_playback.OnFrame(localSlot != coop::players::kPeerIdUnknown ? localSlot : 0, f);
    }

    // Inbound: the session voice inbox into the jitter buffers. One batch drain is one lock per
    // tick, and the buffer is sized so every ring can be full.
    coop::net::Session::VoiceFrameMsg
        inbox[coop::net::kMaxPeers * coop::net::Session::kVoiceRingPerSlot];
    const int got = s->DrainVoiceFrames(inbox, static_cast<int>(coop::net::kMaxPeers) *
                                                   coop::net::Session::kVoiceRingPerSlot);
    for (int i = 0; i < got; ++i) {
        const auto& vm = inbox[i];
        if (vm.senderSlot >= 0 && vm.senderSlot < coop::net::kMaxPeers &&
            vm.senderSlot != localSlot)  // own relayed echo never plays (host never relays back, belt+braces)
            g_playback.OnFrame(vm.senderSlot, vm.frame);
    }
    g_playback.TickDecode();
    coop::voice::engine_play::Tick(g_playback);

    // Listener and speaker positions for the spatial mixer, throttled to about 20 Hz: the block
    // costs two reflected dispatches plus a head read per other peer, and position freshness
    // under 50 ms is inaudible in the attenuation and pan maths, when the frames themselves
    // arrive every 20 ms. The mixer interpolates nothing; it reads the latest atomics.
    static Clock::time_point s_lastPosAt{};
    const auto now = Clock::now();
    if (now - s_lastPosAt >= std::chrono::milliseconds(50)) {
        s_lastPosAt = now;
        // Listener = the local player (actor pos ~ head at voice ranges; yaw =
        // actor yaw -- VOTV is first-person, the body follows the camera).
        void* local = reg.Local();
        ue_wrap::FVector p{};   // unread: the listener keeps its last position and yaw
        ue_wrap::FRotator r{};
        if (local && ue_wrap::engine::TryGetActorLocation(local, p) && ue_wrap::engine::TryGetActorRotation(local, r)) {
            g_playback.SetListener(p.X, p.Y, p.Z, r.Yaw);
            if (g_loopback && localSlot != coop::players::kPeerIdUnknown)
                g_playback.SetSpeaker(localSlot, p.X, p.Y, p.Z, true);
        }
        // Speakers = the peer puppets' heads.
        for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
            if (slot == localSlot) continue;
            coop::RemotePlayer* rp = reg.Puppet(static_cast<uint8_t>(slot));
            if (rp && rp->GetActor()) {
                ue_wrap::FVector hp{};   // unread: the speaker keeps its last position
                if (rp->TryGetPlateAnchor(hp)) g_playback.SetSpeaker(slot, hp.X, hp.Y, hp.Z, true);
            } else {
                g_playback.SetSpeaker(slot, 0, 0, 0, false);
            }
        }
    }

    // VoiceState edges (display-only; first connected tick sends the baseline).
    // voiceDisabled is part of the edge. It is constant inside this gate today, since Tick
    // early-returns when disabled, but the edge must stay correct if a runtime enable toggle
    // ever lands.
    const bool muted = g_capture.Muted();
    const bool disabled = !g_enabled;
    if (muted != g_toldMuted || disabled != g_toldDisabled || g_captureOk != g_toldOpen) {
        g_toldMuted = muted;
        g_toldDisabled = disabled;
        g_toldOpen = g_captureOk;
        NotifyLocalMic();
    }
    if (s->connected() && (!g_sentOnce || muted != g_sentMuted || disabled != g_sentDisabled)) SendLocalState(s);

    SayMissingDevicesOnce();
}

void SetMicObserver(void (*fn)(int slot)) {
    g_micObserver = fn;
    if (!fn) return;
    // The baseline of the talking edge is what is true now, so the first Tick tells nothing stale.
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        bool whisper = false;
        g_lastTalking[slot] = g_playback.IsTalking(slot, &whisper);
        g_lastWhispering[slot] = whisper;
    }
}

void OnVoiceState(const coop::net::VoiceStatePayload& p, uint8_t senderSlot) {
    if (senderSlot >= coop::net::kMaxPeers) return;
    g_peerState[senderSlot].micMuted = p.micMuted != 0;
    g_peerState[senderSlot].voiceDisabled = p.voiceDisabled != 0;
    g_peerState[senderSlot].known = true;
    NotifyMic(senderSlot);
}

void ReplayPeerStatesToSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        if (slot == peerSlot || !g_peerState[slot].known) continue;
        coop::net::VoiceStatePayload p{};
        p.micMuted = g_peerState[slot].micMuted ? 1 : 0;
        p.voiceDisabled = g_peerState[slot].voiceDisabled ? 1 : 0;
        s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::VoiceState, &p, sizeof(p),
                              static_cast<uint8_t>(slot));
    }
    // Our own current state too (the host is slot 0).
    if (g_started && g_enabled) {
        coop::net::VoiceStatePayload p{};
        p.micMuted = g_capture.Muted() ? 1 : 0;
        p.voiceDisabled = 0;
        s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::VoiceState, &p, sizeof(p), 0);
    }
}

void OnDisconnectSlot(int slot) {
    if (slot < 0 || slot >= coop::net::kMaxPeers) return;
    g_playback.ResetSlot(slot);
    // The local player's volume for the person in this slot leaves with them; not in ResetSlot,
    // which also runs at a device reopen (Tick) for people who stay.
    g_playback.SetSlotVolume(slot, 1.0f);
    g_peerState[slot] = WireState{};
    NotifyMic(slot);
}

void OnDisconnect() {
    coop::voice::jam::OnDisconnect();
    coop::voice::walkie::OnDisconnect();
    coop::voice_keys::SetKeys(0, 0, 0, 0);   // no key is judged with no session
    g_capture.Stop();
    g_playback.Stop();
    // A session's volumes end with it (Stop returns early when playback never ran, so it cannot be the place).
    for (int i = 0; i < coop::net::kMaxPeers; ++i) g_playback.SetSlotVolume(i, 1.0f);
    g_started = false;
    g_installed = false;   // the next session's Install must decide again
    g_sentOnce = false;
    g_sendSeq = 0;
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        const bool had = g_peerState[slot].known;
        g_peerState[slot] = WireState{};
        if (had) NotifyMic(slot);
    }
}

// ---- UI surface ----

PeerVoiceState PeerVoiceStateFor(int slot) {
    PeerVoiceState out;
    if (slot < 0 || slot >= coop::net::kMaxPeers) return out;
    bool whisper = false;
    out.talking = g_playback.IsTalking(slot, &whisper);
    out.whispering = whisper;
    out.micMuted = g_peerState[slot].micMuted;
    out.voiceDisabled = g_peerState[slot].voiceDisabled;
    return out;
}

VoiceIcon IconForSlot(int slot) {
    // The SVC nameplate priority chain (design SS3.1), groups skipped; the
    // MicMuted extension is our deliberate divergence (VoiceState carries it).
    const PeerVoiceState st = PeerVoiceStateFor(slot);
    if (st.whispering) return VoiceIcon::Whispering;
    if (st.talking) return VoiceIcon::Talking;
    if (st.voiceDisabled) return VoiceIcon::Disabled;
    if (st.micMuted) return VoiceIcon::MicMuted;
    return VoiceIcon::None;
}

VoiceIcon LocalHudIcon() {
    if (!g_enabled) return VoiceIcon::Disabled;
    if (!g_started) return VoiceIcon::None;
    if (g_capture.Muted()) return VoiceIcon::MicMuted;
    if (g_capture.IsWhispering()) return VoiceIcon::Whispering;
    if (g_capture.IsOnRadio()) return VoiceIcon::Radio;
    if (g_capture.IsTransmitting()) return VoiceIcon::Talking;
    return VoiceIcon::None;
}

bool Enabled() { return g_enabled && g_started; }
bool HeardOnRadio(int slot) {
    return g_started && slot != coop::players::Registry::Get().LocalPeerId() && g_playback.IsOnRadio(slot);
}
bool TalkKeyHeldWithoutMicrophone() {
    // With no device the capture has no thread to read the talk keys, so they are read here.
    return g_started && !g_captureOk && !g_capture.ActivationMode() && g_capture.TalkKeyHeld();
}
float RangeCm() { return g_playback.DistanceCm(); }
bool ThroughGame() { return g_playback.ThroughGame(); }
bool Muted() { return g_capture.Muted(); }
void SetMuted(bool m) { g_capture.SetMuted(m); }
bool MicrophoneOpen() { return g_started && g_captureOk; }
void DrillNoMicrophone(bool on) {
    g_drillNoMic = on;
    RequestDevicesRestart();
}
float MicLevelDb() { return g_capture.MicLevelDb(); }
float MasterVolume() { return g_playback.MasterVolume(); }
uint32_t Reopens() { return g_reopens.load(); }

void SetSlotVolume(int slot, float v) { g_playback.SetSlotVolume(slot, v); }
float SlotVolume(int slot) { return g_playback.SlotVolume(slot); }
coop::voice::SlotCounts DrillCountsOf(int slot) { return g_playback.CountsOf(slot); }
void DrillBurst(int frames, coop::voice::Burst kind) { g_capture.BurstFrames(frames, kind); }
bool DrillBurstIdle() { return g_capture.BurstIdle(); }
void DrillCaptureReach(bool all) { g_capture.SetRadioReaches(all); }
bool DrillCaptureReaches() { return g_capture.RadioReaches(); }

}  // namespace coop::voice_chat
