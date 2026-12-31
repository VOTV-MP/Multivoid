// coop/voice/voice_chat.cpp -- see coop/voice/voice_chat.h.

#include "coop/voice/voice_chat.h"

#include "coop/input/key_token.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_carry.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/remote_prop.h"
#include "coop/session/join_progress.h"  // Active: the join's cover is up
#include "coop/voice/jam.h"
#include "coop/voice/voice_capture.h"
#include "coop/voice/voice_engine_play.h"
#include "coop/voice/voice_keys.h"
#include "coop/voice/voice_playback.h"
#include "coop/voice/voice_gain.h"
#include "coop/voice/voice_walls.h"

#include "coop/config/config.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/game_mix_tap.h"
#include "ue_wrap/core/log.h"

#include "l10n/l10n.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>

namespace coop::voice_chat {
namespace {

namespace CFG = coop::config;
using coop::input::key_token::KeyOfToken;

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
std::function<void(int16_t* frame)> g_drillSource;  // [dev] DrillCaptureSource
bool g_noMicSaid = false;       // once per run of the game: a player with no microphone knows it after the first line
bool g_noOutputSaid = false;    // once per run of the game, the same for a sound output that did not open
// The echo filter's two, game thread: whether StartDevices found the filter wanted, and whether the capture's reference, the
// game's mix (ue_wrap/engine/game_mix_tap), is held.
bool g_echoWanted = false;
bool g_mixHeld = false;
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

// Whether the capture makes its own signal and opens no device: the developer's test tone, and the echo drill on either peer.
bool NoDeviceCapture() {
    return CFG::ResolveFlag(coop::config_registry::rows::voice_test_tone) ||
           CFG::ResolveFlag(coop::config_registry::rows::echo_drill);
}

// Whether the microphone is to have the echo filter: the row is on, the others' voices play through the game's sound, which is
// what the filter hears, and the capture is not the developer's sine.
bool EchoWanted() {
    return CFG::ResolveFlag(coop::config_registry::rows::voice_echo_cancellation) &&
           CFG::ResolveFlag(coop::config_registry::rows::voice_through_game) &&
           !(NoDeviceCapture() && !g_drillSource);
}

// The capture first, so that its echo filter has ended before the mix is let go.
void StopCapture() {
    g_capture.Stop();
    if (!g_mixHeld) return;
    ue_wrap::game_mix_tap::Release();
    g_mixHeld = false;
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
    cc.noiseSuppression = CFG::ResolveFlag(coop::config_registry::rows::voice_noise_suppression);
    g_playback.SetWalls(CFG::ResolveFlag(coop::config_registry::rows::voice_walls));
    cc.testTone = NoDeviceCapture();
    cc.testSource = g_drillSource;
    cc.echoWireOff = CFG::ResolveFlag(coop::config_registry::rows::echo_wire_off);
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
    // The mix is held from before the capture starts until it has stopped; with no tap the microphone goes out unfiltered.
    g_echoWanted = EchoWanted();
    if (g_echoWanted && !g_drillNoMic && ue_wrap::game_mix_tap::Acquire()) {
        g_mixHeld = true;
        cc.echoReference = &ue_wrap::game_mix_tap::Mix();
    }
    g_captureOk = !g_drillNoMic && g_capture.Start(cc);
    if (!g_captureOk) StopCapture();   // no capture: the mix is let go
    UE_LOGI("voice_chat: devices (capture=%s playback=%s loopback=%d tone=%d echo=%d)",
            g_captureOk ? "ok" : "OFF", g_playbackOk ? "ok" : "OFF",
            g_loopback ? 1 : 0, cc.testTone ? 1 : 0, g_mixHeld ? 1 : 0);
}

uint64_t g_refusedApart[coop::net::kMaxPeers] = {};  // [dev] radio frames dropped as from another level, per sender

// The radio does not cross between levels: whether `slot`'s player and this one are in different ones now, by this
// machine's own visit and the speaker's last pose (coop/player/level_visit). The developer red voice_radio_away_off: never.
bool RadioApart(int slot) {
    static const bool off = CFG::ResolveFlag(coop::config_registry::rows::voice_radio_away_off);
    return !off && (coop::level_visit::CurrentLevel() != nullptr || coop::level_visit::SlotBelow(slot));
}

// The radio key held while nobody hears it: static on this player's own voice channel, which is free for it but under the
// developer loopback. It passes the radio's sound like any radio voice. Samples are made only while it plays, as many as
// the clock says are due, 100 ms ahead. What the capture sends is still sent; it is dropped where it arrives.
constexpr int kStaticMaxSamples = 4800;   // 100 ms at 48 kHz
constexpr std::chrono::milliseconds kStaticAhead{100};
bool g_staticOn = false;
std::chrono::steady_clock::time_point g_staticAt{};   // the clock time the samples made so far reach
uint32_t g_noise = 0x9E3779B9u;

void TickJamStatic(uint8_t localSlot) {
    const bool on = localSlot < coop::net::kMaxPeers && !g_loopback && RadioJammed();
    if (!on && !g_staticOn) return;
    const auto now = std::chrono::steady_clock::now();
    if (on != g_staticOn) {
        g_staticOn = on;
        UE_LOGI("voice_chat: the radio key %s", on ? "is held in a jam: static here, nobody hears it" : "let go of the jam");
        if (!on) g_playback.EndLocal(localSlot);
        g_staticAt = now - kStaticAhead;
    }
    if (!on) return;
    int64_t due = std::chrono::duration_cast<std::chrono::microseconds>(now - g_staticAt).count() * 48 / 1000;
    if (due <= 0) return;
    if (due > kStaticMaxSamples) {   // a long hitch: the backlog is not made up
        due = kStaticMaxSamples;
        g_staticAt = now;
    } else {
        g_staticAt += std::chrono::microseconds(due * 1000 / 48);
    }
    int16_t pcm[kStaticMaxSamples];
    for (int64_t i = 0; i < due; ++i) {
        g_noise ^= g_noise << 13, g_noise ^= g_noise >> 17, g_noise ^= g_noise << 5;   // xorshift, white
        pcm[i] = static_cast<int16_t>(static_cast<int32_t>(g_noise) / 2147483648.0f * 0.05f * 32767.0f);
    }
    g_playback.PlayLocal(localSlot, pcm, static_cast<int>(due));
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

// The ears: the view's own place and yaw, where the engine hears the game's sounds from, so a voice's loudness, side and walls agree
// with its panning (a lean, a seat, a crouch and a free camera included). Without a camera, the body's.
bool ReadEars(void* local, ue_wrap::FVector& at, float& yaw) {
    at = ue_wrap::engine::GetCameraLocation();   // zero when it did not read, which no view is at
    if (at.X != 0.f || at.Y != 0.f || at.Z != 0.f) {
        yaw = ue_wrap::engine::GetCameraRotation().Yaw;
        return true;
    }
    ue_wrap::FRotator r{};
    if (!ue_wrap::engine::TryGetActorLocation(local, at) || !ue_wrap::engine::TryGetActorRotation(local, r)) return false;
    at.Z += 65.f;   // the capsule's centre to the head
    yaw = r.Yaw;
    return true;
}

// Where the listener and the speakers are and what stands between them. A slot that is heard now (`speaks`, or its voice still plays)
// is placed at every tick, since a speaker who walks past at arm's length crosses from ear to ear in a few of them; the rest are not
// placed at all: their first frame is, before it is decoded. An ear that did not read keeps its last place, and so does a head.
void PlaceVoices(const bool (&speaks)[coop::net::kMaxPeers], uint8_t localSlot) {
    auto& reg = coop::players::Registry::Get();
    void* const local = reg.Local();
    if (!local) return;
    bool any = g_loopback;
    bool heard[coop::net::kMaxPeers] = {};
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        heard[slot] = slot != localSlot && (speaks[slot] || g_playback.IsTalking(slot));
        any = any || heard[slot];
    }
    if (!any) return;
    ue_wrap::FVector ear{};
    float yaw = 0.f;
    if (!ReadEars(local, ear, yaw)) return;
    g_playback.SetListener(ear.X, ear.Y, ear.Z, yaw);
    if (g_loopback && localSlot != coop::players::kPeerIdUnknown) g_playback.SetSpeaker(localSlot, ear.X, ear.Y, ear.Z, true);

    const bool walls = g_playback.Walls();
    void* bodies[coop::net::kMaxPeers] = {};
    ue_wrap::FVector heads[coop::net::kMaxPeers] = {};
    // Every heard speaker is placed; `heard` stays set only for those a wall can matter for.
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        if (!heard[slot]) continue;
        coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(slot));
        if (!rp || !rp->GetActor()) {
            g_playback.SetSpeaker(slot, 0, 0, 0, false);
            coop::voice::walls::Reset(slot);
            heard[slot] = false;
            continue;
        }
        ue_wrap::FVector head{};
        if (!rp->TryGetHeadPosition(head)) {
            heard[slot] = false;
            continue;
        }
        g_playback.SetSpeaker(slot, head.X, head.Y, head.Z, true);
        const float dx = head.X - ear.X, dy = head.Y - ear.Y, dz = head.Z - ear.Z;
        const bool whispering = g_playback.Whispering(slot);
        const float range = g_playback.DistanceCm();
        // No wall is asked about for a voice that has no distance either (an unlimited range, the radio) or is out of reach.
        if (!walls || !coop::voice::HasReach(range, whispering) || g_playback.IsOnRadio(slot) ||
            coop::voice::DistanceGain(std::sqrt(dx * dx + dy * dy + dz * dz), dz, range, whispering, walls) <= 0.f) {
            g_playback.SetObstruction(slot, 0.f);
            coop::voice::walls::Reset(slot);
            heard[slot] = false;
            continue;
        }
        bodies[slot] = rp->GetActor();
        heads[slot] = head;
    }
    // One speaker is traced a tick (coop/voice/voice_walls); the others ease toward their last answer.
    const int due = coop::voice::walls::Due(heard);
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        if (!heard[slot]) continue;
        void* ignore[7];
        int n = 0;
        if (slot == due) {   // what either player holds or drives is not between them
            ignore[n++] = bodies[slot];
            if (void* held = coop::remote_prop::DrivenActorOf(slot)) ignore[n++] = held;
            ue_wrap::engine::MainPlayerGrabState theirs{};   // the host carries a client's clump in the hand of its puppet
            if (ue_wrap::engine::ReadMainPlayerGrabState(bodies[slot], theirs) && theirs.grabbingActor) ignore[n++] = theirs.grabbingActor;
            if (void* seat = coop::atv_sync::ActorSeatedBy(static_cast<uint8_t>(slot))) ignore[n++] = seat;
            if (void* held = coop::hand_carry::LocalHeld()) ignore[n++] = held;
            ue_wrap::engine::MainPlayerGrabState grab{};
            if (ue_wrap::engine::ReadMainPlayerGrabState(local, grab) && grab.grabbingActor) ignore[n++] = grab.grabbingActor;
            if (localSlot != coop::players::kPeerIdUnknown)
                if (void* seat = coop::atv_sync::ActorSeatedBy(localSlot)) ignore[n++] = seat;
        }
        g_playback.SetObstruction(slot, coop::voice::walls::Update(slot, local, ear, heads[slot], ignore, n, slot == due));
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

// voice.echo_cancellation, and voice.through_game for the filter's sake: the devices reopen only when what is wanted of the
// capture changes.
void OnVoiceEchoRowChanged() {
    const bool wanted = EchoWanted();
    if (wanted == g_echoWanted) return;
    UE_LOGI("voice_chat: echo cancellation is now %s; the devices reopen at the next voice tick in a session",
            wanted ? "wanted" : "not wanted");
    RequestDevicesRestart();
}

// The setting's own change event: engine calls are game-thread, so it raises a flag the next Tick answers.
void OnVoiceThroughGameRowChanged() {
    UE_LOGI("voice_chat: voice.through_game changed; the output switches at the next voice tick in a session");
    g_throughGameChanged.store(true, std::memory_order_release);
    OnVoiceEchoRowChanged();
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

void OnVoiceNoiseRowChanged() {
    g_capture.SetNoiseSuppression(CFG::ResolveFlag(coop::config_registry::rows::voice_noise_suppression));
}

// Walls muffle voices: the host's in a session, like the range.
void OnVoiceWallsRowChanged() {
    const bool walls = CFG::ResolveFlag(coop::config_registry::rows::voice_walls);
    g_playback.SetWalls(walls);
    UE_LOGI("voice_chat: walls %s voices", walls ? "muffle" : "do not muffle");
}

// The server rule voice.radio_reach_all, applied at both ends this process has: its capture stops marking, and a host's relay
// (coop/net/radio_relay) clears the mark a frame still carries. The row's subscriber is the one writer: a host's session
// layer tells every server row as it begins (config_session.cpp, SessionLayerBegin), which may run before the transport
// does, so the relay takes the value whatever the session's state. A client's relay is never asked.
void OnVoiceRadioReachRowChanged() {
    const bool all = CFG::ResolveFlag(coop::config_registry::rows::voice_radio_reach_all);
    g_capture.SetRadioReaches(all);
    const std::string red = CFG::ResolveEnum(coop::config_registry::rows::radio_rule_red);
    auto& relay = g_session.load(std::memory_order_acquire)->RadioRelayState();
    relay.SetKeepsFlag(red == "keep");
    if (red != "relay") relay.SetReachAll(all);  // [dev] the red: the relay is never told
    UE_LOGI("voice_chat: the radio key reaches %s", all ? "everyone" : "as far as the voice range");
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
    CFG::Subscribe(::coop::config_registry::rows::voice_echo_cancellation, &OnVoiceEchoRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_threshold_db, &OnVoiceThresholdRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_mic_gain_db, &OnVoiceGainRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_volume, &OnVoiceVolumeRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_distance_cm, &OnVoiceRangeRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_radio_reach_all, &OnVoiceRadioReachRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_noise_suppression, &OnVoiceNoiseRowChanged);
    CFG::Subscribe(::coop::config_registry::rows::voice_walls, &OnVoiceWallsRowChanged);
}

void Install(coop::net::Session* session) {
    // The radios' jam is the host's session's, whether or not this host's own voice is on: it drops the others' radio frames.
    coop::voice::jam::Install(session);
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
        StopCapture();
        g_playback.Stop();
        StartDevices();
        g_reopens.fetch_add(1);
    }
    // The output switch: every open voice ends and the next spurt opens on the new path. A device reopen above already read the row.
    if (g_throughGameChanged.exchange(false, std::memory_order_acq_rel))
        g_playbackOk = g_playback.SetThroughGame(CFG::ResolveFlag(coop::config_registry::rows::voice_through_game));

    if (g_mixHeld) ue_wrap::game_mix_tap::LogUnusable();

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
    // A radio frame with audio from a player in another level is dropped ahead of everything: it loses its sender, and
    // neither loop below takes it. A stop marker passes, so a burst heard before still ends.
    for (int i = 0; i < got; ++i) {
        auto& vm = inbox[i];
        const bool radioAudio = (vm.frame.flags & coop::net::kVoiceFlagRadio) != 0 &&
                                (vm.frame.flags & coop::net::kVoiceFlagStop) == 0 && vm.frame.opusLen != 0;
        if (!radioAudio || vm.senderSlot < 0 || vm.senderSlot >= coop::net::kMaxPeers || !RadioApart(vm.senderSlot)) continue;
        ++g_refusedApart[vm.senderSlot];
        g_playback.DropHeld(vm.senderSlot);   // those before it would else play 100 ms on
        vm.senderSlot = -1;
    }
    bool speaks[coop::net::kMaxPeers] = {};
    for (int i = 0; i < got; ++i)
        if (inbox[i].senderSlot >= 0 && inbox[i].senderSlot < coop::net::kMaxPeers) speaks[inbox[i].senderSlot] = true;
    // Before the frames are decoded: a voice that starts now takes its loudness, its side and its walls from where its speaker is.
    PlaceVoices(speaks, localSlot);
    for (int i = 0; i < got; ++i) {
        const auto& vm = inbox[i];
        if (vm.senderSlot >= 0 && vm.senderSlot < coop::net::kMaxPeers &&
            vm.senderSlot != localSlot)  // own relayed echo never plays (host never relays back, belt+braces)
            g_playback.OnFrame(vm.senderSlot, vm.frame);
    }
    g_playback.TickDecode();
    coop::voice::engine_play::Tick(g_playback);
    TickJamStatic(localSlot);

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
    coop::voice::jam::ReplayToSlot(peerSlot);   // whether or not the host's own voice is on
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
    coop::voice::walls::Reset(slot);
    // The local player's volume for the person in this slot leaves with them; not in ResetSlot,
    // which also runs at a device reopen (Tick) for people who stay.
    g_playback.SetSlotVolume(slot, 1.0f);
    g_peerState[slot] = WireState{};
    NotifyMic(slot);
}

void OnDisconnect() {
    coop::voice::jam::OnDisconnect();
    coop::voice_keys::SetKeys(0, 0, 0, 0);   // no key is judged with no session
    StopCapture();
    g_playback.Stop();
    g_staticOn = false;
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
    if (HeardOnRadio(slot)) return VoiceIcon::Radio;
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
bool RadioJammed() {
    // With the reach rule off no frame is on the radio. With nobody connected the voice lines are hidden, and a static
    // nothing explains is worse than silence.
    auto* s = g_session.load(std::memory_order_acquire);
    return g_started && s && s->connected() && g_capture.IsOnRadio() &&
           (coop::voice::jam::Jammed() || coop::level_visit::CurrentLevel() != nullptr);
}
bool TalkKeyHeldWithoutMicrophone() {
    // With no device the capture has no thread to read the talk keys, so they are read here.
    return g_started && !g_captureOk && !g_capture.ActivationMode() && g_capture.TalkKeyHeld();
}
float RangeCm() { return g_playback.DistanceCm(); }
bool Walls() { return g_playback.Walls(); }
bool ThroughGame() { return g_playback.ThroughGame(); }
bool EchoUnavailable() { return ue_wrap::game_mix_tap::CodeRefused(); }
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
uint64_t DrillRefusedApart(int slot) { return slot >= 0 && slot < coop::net::kMaxPeers ? g_refusedApart[slot] : 0; }
void DrillBurst(int frames, coop::voice::Burst kind) { g_capture.BurstFrames(frames, kind); }
bool DrillBurstIdle() { return g_capture.BurstIdle(); }
void DrillCaptureReach(bool all) { g_capture.SetRadioReaches(all); }
bool DrillCaptureReaches() { return g_capture.RadioReaches(); }
void DrillCaptureSource(std::function<void(int16_t* frame)> source) {
    if (!source && !g_drillSource) return;
    g_drillSource = std::move(source);
    RequestDevicesRestart();
}
const std::vector<coop::voice::TestFrame>& DrillCaptureRecord() { return g_capture.TestRecord(); }
bool DrillEchoRunning() { return g_started && g_captureOk && g_capture.EchoRunning(); }

}  // namespace coop::voice_chat
