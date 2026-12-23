// coop/voice/jam_notice.cpp -- see coop/voice/jam_notice.h.

#include "coop/voice/jam_notice.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/puppet_events.h"

#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::voice::jam_notice {
namespace {

namespace N = coop::net;

std::atomic<N::Session*> g_session{nullptr};
bool g_listening = false;           // the pose listener is registered (once per process)
uint8_t g_sent[N::kMaxPeers] = {};  // HOST: each client's word as last sent
bool g_said[N::kMaxPeers] = {};     // HOST: and whether one was
uint8_t g_hostWord = 0;             // CLIENT: the host's last word
uint32_t g_noise = 0x9E3779B9u;     // the static's generator
float g_low = 0.f, g_high = 0.f;

// Developer reds of the voice engine drill, latched on first use: no player counts as away, and no client is told its jam.
bool AwayOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_radio_away_off); return v; }
bool TellOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_jam_tell_off); return v; }

N::Session* HostSession() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Host ? s : nullptr;
}

uint8_t WhyFor(N::Session& s, int slot) {
    uint8_t why = s.VoiceJamState().Count() > 0 ? N::kRadioJamEvent : 0;
    if (s.VoiceJamState().Away(slot)) why |= N::kRadioJamAway;
    return why;
}

// The client's word, sent when it changed and the client has a world to hear it in; `force` sends a joiner's either way.
void Say(N::Session& s, int slot, bool force) {
    if (slot <= 0 || slot >= N::kMaxPeers || TellOff() || !s.IsSlotWorldReady(slot)) return;
    const uint8_t why = WhyFor(s, slot);
    if (!force && g_said[slot] && g_sent[slot] == why) return;
    N::RadioJamPayload p{};
    p.why = why;
    if (!s.SendReliableToSlot(slot, N::ReliableKind::RadioJam, &p, sizeof(p))) return;
    g_sent[slot] = why;
    g_said[slot] = true;
}

void SetAway(N::Session& s, int slot, bool away) {
    if (AwayOff() || away == s.VoiceJamState().Away(slot)) return;
    s.VoiceJamState().SetAway(slot, away);
    UE_LOGI("voice_jam: slot %d is %s (%u radio frame(s) dropped so far)", slot,
            away ? "in another level: its radio is JAMMED both ways" : "back in the world: its radio is the event jam's again",
            s.VoiceJamState().Dropped());
    Say(s, slot, false);
}

void OnPose(uint8_t slot, const N::PoseSnapshot& pose) {
    N::Session* const s = HostSession();
    if (s && slot > 0 && slot < N::kMaxPeers) SetAway(*s, slot, pose.z < coop::level_visit::kVisitFloorZ);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_listening) g_listening = coop::puppet_events::AddPoseListener(&OnPose);
}

void OnJamEdge() {
    N::Session* const s = HostSession();
    for (int slot = 1; s && slot < N::kMaxPeers; ++slot) Say(*s, slot, false);
}

void OnOwnVisit(bool inMap) {
    if (N::Session* const s = HostSession()) SetAway(*s, 0, inMap);
}

void ReplayToSlot(int slot) {
    if (N::Session* const s = HostSession()) Say(*s, slot, true);
}

void OnPeerLeft(int slot) {
    if (slot <= 0 || slot >= N::kMaxPeers) return;
    if (N::Session* const s = g_session.load(std::memory_order_acquire)) s->VoiceJamState().SetAway(slot, false);
    g_said[slot] = false;
    g_sent[slot] = 0;
}

void OnDisconnect() {
    if (N::Session* const s = g_session.load(std::memory_order_acquire)) s->VoiceJamState().ClearAway();
    g_session.store(nullptr, std::memory_order_release);
    g_hostWord = 0;
    for (int i = 0; i < N::kMaxPeers; ++i) {
        g_said[i] = false;
        g_sent[i] = 0;
    }
}

void OnRadioJam(const N::RadioJamPayload& p) {
    if (p.why == g_hostWord) return;
    UE_LOGI("voice_jam: the host says this radio is %s%s%s", p.why ? "JAMMED" : "clear",
            (p.why & N::kRadioJamEvent) ? " (an event)" : "", (p.why & N::kRadioJamAway) ? " (another level)" : "");
    g_hostWord = p.why;
}

uint8_t LocalWhy() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return 0;
    return s->role() == N::Role::Host ? WhyFor(*s, 0) : g_hostWord;
}

void MakeStatic(int16_t* out, int count) {
    // White noise through a band (a fast low-pass less a slow one: the radio's hiss) and a rare crackle, about -26 dB.
    constexpr float kLevel = 0.05f * 32767.f;
    for (int i = 0; i < count; ++i) {
        g_noise ^= g_noise << 13;
        g_noise ^= g_noise >> 17;
        g_noise ^= g_noise << 5;
        const float white = static_cast<float>(static_cast<int32_t>(g_noise)) / 2147483648.0f;
        g_low += 0.45f * (white - g_low);
        g_high += 0.03f * (g_low - g_high);
        float v = (g_low - g_high) * 2.0f;
        if ((g_noise & 0x7FFu) == 0u) v += (g_noise & 0x800u) ? 0.6f : -0.6f;
        out[i] = static_cast<int16_t>(v * kLevel);
    }
}

}  // namespace coop::voice::jam_notice
