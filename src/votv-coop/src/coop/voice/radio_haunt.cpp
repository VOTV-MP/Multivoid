// coop/voice/radio_haunt.cpp -- see coop/voice/radio_haunt.h.

#include "coop/voice/radio_haunt.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/mirror_managers.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/slot_state.h"
#include "coop/voice/echo_store.h"
#include "coop/voice/haunt_sound.h"
#include "coop/voice/radio_peers.h"
#include "coop/voice/voice_playback.h"
#include "coop/voice/walkie.h"
#include "coop/world/rare_roll.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/daynightcycle.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace coop::voice::radio_haunt {
namespace {

namespace N  = coop::net;
namespace RP = coop::voice::radio_peers;
namespace SS = coop::slot_state;
namespace RR = coop::rare_roll;

constexpr int kSlots = N::kMaxPeers;
constexpr int kDay = 1440;

// ---- how rare ----

constexpr uint64_t kEchoMinMs = 45ull * 60 * 1000, kEchoMaxMs = 80ull * 60 * 1000;
constexpr float kEchoChance = 0.015f, kEchoRise = 0.0015f;   // of a roll every 100 to 200 minutes of the game's day
constexpr float kCrackleChance = 0.6f;                      // of each creature that comes near
constexpr int   kCrackleRestMin = 240;                      // the game's minutes one player is left alone after it
constexpr float kCrackleNearCm = 6000.f, kCrackleFarCm = 7500.f;
constexpr float kAnswerChance = 0.22f;                      // of each phrase said into nothing but static
constexpr int   kAnswerRestMin = kDay;
constexpr float kAnswerLoss = 0.97f;
constexpr float kHushChance = 0.45f, kHushSpawnChance = 0.3f;
constexpr int   kHushRestMin = kDay;
constexpr int   kHushLeadMin = 30, kHushLeastMin = 12;      // the game's minutes from it to what comes: a minute is 3 s
constexpr ULONGLONG kBetweenMs = 240000;                    // any two to one player

// What happens at a known hour of the story and is no gift: the day, the hour and the minute of the game's own table.
struct Bad { int16_t day; uint8_t hour, minute; };
constexpr Bad kBad[] = {{4, 23, 27}, {7, 1, 44}, {11, 0, 38}, {13, 19, 17}, {16, 1, 0}, {16, 1, 11}, {19, 1, 2}, {23, 2, 3}, {26, 11, 27},
                        {28, 2, 0}, {30, 18, 0}, {32, 18, 0}, {37, 11, 0}, {38, 0, 0}, {39, 23, 11}, {40, 4, 18}, {41, 22, 28},
                        {42, 17, 1}, {43, 18, 1}, {46, 3, 0}, {47, 0, 1}};

// The creatures a radio warns of, and of those the ones that come from afar to hunt.
constexpr std::string_view kHunters[] = {"fossilhound_C", "npc_krampus_C", "killerwisp_C", "grayTest_C", "tentacleBall_C", "antibreather_C",
                                         "geomOcta_C"};
constexpr std::string_view kNear[] = {"npc_zombie_C", "npc_goreSlither_C", "eg_C", "ventCrawler_C", "npc_ariral_shooter_C", "eriePlushLive_C",
                                      "npc_orborb_C"};

template <size_t K>
bool In(const std::string_view (&names)[K], const std::string& name) {
    return std::find(std::begin(names), std::end(names), std::string_view(name)) != std::end(names);
}

// ---- state ----

EchoStore g_store;
N::Session* g_session = nullptr;

struct Player {
    ULONGLONG lastHaunt = 0;
    int64_t crackleFrom = 0, answerFrom = 0;   // the game's minute the next one may be from
    ULONGLONG spokeFrom = 0, spokeLast = 0;    // the phrase on the air now
    int phrases = 0;                           // said into the static since the last answer
    bool beside = false;
};
Player g_player[kSlots];
RR::Clock g_echo{100, 200, kEchoChance, kEchoRise};
int64_t g_hushFrom = 0, g_badDone = -1;
std::unordered_set<uint32_t> g_seen;   // the hunters already met with
bool g_seenRead = false;
uint32_t g_rng = 0;
ULONGLONG g_nextLook = 0;
uint32_t g_played[static_cast<int>(Kind::kCount)] = {};

// What plays here now.
struct Playing {
    bool on = false;
    Kind kind = Kind::Echo;
    ULONGLONG from = 0;
    int frames = 0;            // fed
    Phrase phrase;
    size_t byteAt = 0;
    HauntVoice sound;
    bool hushing = false;      // the static is out
    ULONGLONG hushTo = 0;
};
Playing g_now;
uint32_t g_ghostSeq = 1;

// [dev] The drill: phrases a few seconds old may come again, and nothing comes by itself.
bool Drilled() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::radio_haunt_drill) != "off";
    return on;
}

bool RuleOn() { return coop::config::ResolveFlag(::coop::config_registry::rows::voice_radio_haunts) && walkie::Needed(); }

// This machine's player can hear any of it.
bool Hears() {
    ue_wrap::FVector at{};
    return walkie::OnAir() && SS::About(SS::Mine(), at);
}

bool Minutes(int64_t& out) {
    int32_t h = 0, m = 0, d = 0;
    if (!ue_wrap::daynightcycle::ReadTimeZ(h, m, d)) return false;
    out = static_cast<int64_t>(d) * kDay + h * 60 + m;
    return true;
}

// ---- playing ----

void Finish(Playback& pb) {
    if (g_now.on && g_now.frames > 0) {
        N::VoiceFramePayload stop{};
        stop.flags = N::kVoiceFlagStop | N::kVoiceFlagRadio;
        stop.seq = g_ghostSeq++;
        pb.OnFrame(kGhostChannel, stop);
    }
    g_now.on = false;
}

void Play(const N::RadioHauntPayload& p) {
    const Kind kind = static_cast<Kind>(p.kind);
    if (g_now.on || g_now.hushing || !Hears()) return;
    Playing now;
    now.kind = kind;
    if (kind == Kind::Echo) {
        const Phrase* const said = p.voiceSlot == SS::Mine() || !RP::EchoAllowed(p.voiceSlot) ? nullptr : g_store.Find(p.voiceSlot, p.firstSeq);
        if (!said) return;   // it is this player's own, or this peer was not here to keep it
        now.phrase = *said;
    } else {
        now.sound.Start(kind == Kind::Crackle ? HauntSound::Crackle : kind == Kind::Answer ? HauntSound::Murmur : HauntSound::Static, p.seed);
    }
    now.on = true;
    now.from = ::GetTickCount64();
    g_now = std::move(now);
    ++g_played[p.kind];
    UE_LOGI("radio_haunt: kind %u plays", static_cast<unsigned>(p.kind));
}

// One frame, 20 ms, into the ghost channel; false when it is over.
bool FeedOne(Playback& pb) {
    if (g_now.kind == Kind::Echo) {
        const size_t i = static_cast<size_t>(g_now.frames);
        if (i >= g_now.phrase.lengths.size()) return false;
        N::VoiceFramePayload f{};
        f.flags = N::kVoiceFlagRadio;
        f.seq = g_ghostSeq++;
        f.opusLen = g_now.phrase.lengths[i];
        std::memcpy(f.opus, g_now.phrase.bytes.data() + g_now.byteAt, f.opusLen);
        g_now.byteAt += f.opusLen;
        pb.OnFrame(kGhostChannel, f);
        return true;
    }
    int16_t pcm[960];
    if (!g_now.sound.Fill(pcm, 960)) return false;
    pb.FeedGhost(pcm, 960);
    return true;
}

void PlayTick(Playback& pb) {
    const ULONGLONG now = ::GetTickCount64();
    if (g_now.hushing && now >= g_now.hushTo) {
        g_now.hushing = false;
        pb.SetHushed(false);
    }
    if (!g_now.on) return;
    if (!Hears()) return Finish(pb);
    const float t = static_cast<float>(now - g_now.from) / 1000.f;
    switch (g_now.kind) {
    case Kind::Echo:    pb.SetGhostLoss(0.48f); break;
    case Kind::Crackle: pb.SetGhostLoss(0.2f); break;
    case Kind::Answer:  pb.SetGhostLoss(0.53f); break;
    default:            pb.SetGhostLoss((std::min)(0.15f + t / 20.f, 0.85f)); break;   // it swells
    }
    const int due = static_cast<int>((now - g_now.from) / 20) + 6;
    for (int i = 0; i < 25 && g_now.frames < due; ++i) {
        if (!FeedOne(pb)) {
            const bool hush = g_now.kind == Kind::Hush;
            Finish(pb);
            if (hush) {
                g_now.hushing = true;
                g_now.hushTo = now + 60000;
                pb.SetHushed(true);
            }
            return;
        }
        ++g_now.frames;
    }
}

// ---- the host's choice ----

// `slot` -1: everyone whose walkie-talkie is on, and so many are told.
int Send(N::Session& s, Kind kind, int slot, int voiceSlot = 0xFF, uint32_t firstSeq = 0) {
    N::RadioHauntPayload p{};
    p.kind = static_cast<uint8_t>(kind);
    p.voiceSlot = static_cast<uint8_t>(voiceSlot);
    p.seed = RR::Next(g_rng);
    p.firstSeq = firstSeq;
    int told = 0;
    for (int i = 0; i < kSlots; ++i) {
        if ((slot >= 0 && i != slot) || !RP::Of(i).on) continue;
        if (i != SS::Mine() && !s.IsSlotWorldReady(i)) continue;
        g_player[i].lastHaunt = ::GetTickCount64();
        ++told;
        if (i == SS::Mine()) Play(p);
        else s.SendReliableToSlot(i, N::ReliableKind::RadioHaunt, &p, sizeof(p));
    }
    UE_LOGI("radio_haunt: kind %u to %d player(s)", static_cast<unsigned>(p.kind), told);
    return told;
}

bool Rested(int slot) { return ::GetTickCount64() - g_player[slot].lastHaunt >= kBetweenMs || g_player[slot].lastHaunt == 0; }

// Someone but `but` whose radio is on.
bool SomebodyListens(int but) {
    for (int i = 0; i < kSlots; ++i)
        if (i != but && RP::Of(i).on && RP::Of(i).loss < 1.f) return true;
    return false;
}

void SendEcho(N::Session& s) {
    int who = -1;
    uint32_t first = 0;
    if (g_store.Pick(::GetTickCount64(), kEchoMinMs, kEchoMaxMs, RR::Next(g_rng), who, first) && SomebodyListens(who))
        Send(s, Kind::Echo, -1, who, first);
}

void ChooseHush(N::Session& s, int64_t minute) {
    if (minute < g_hushFrom) return;
    for (const Bad& b : kBad) {
        const int64_t at = static_cast<int64_t>(b.day) * kDay + b.hour * 60 + b.minute;
        if (at <= g_badDone || at - minute > kHushLeadMin || at - minute < kHushLeastMin) continue;
        g_badDone = at;   // one roll for each
        if (RR::Unit(g_rng) >= kHushChance) return;
        g_hushFrom = minute + kHushRestMin;
        Send(s, Kind::Hush, -1);
        return;
    }
}

// The hunters and the near ones, met with their places: a new hunter may bring a hush, one near a player a crackle.
void LookAtCreatures(N::Session& s, int64_t minute, bool jammed) {
    std::vector<coop::element::Npc*> npcs;
    coop::element::NpcMirrors().Snapshot(npcs);
    std::vector<ue_wrap::FVector> places;
    bool fresh = false;
    for (coop::element::Npc* npc : npcs) {
        void* const actor = npc ? npc->LiveActor() : nullptr;
        if (!actor) continue;
        const bool hunter = In(kHunters, npc->GetTypeName());
        if (!hunter && !In(kNear, npc->GetTypeName())) continue;
        if (hunter && g_seen.insert(npc->GetId()).second) fresh = true;
        ue_wrap::FVector at{};
        if (ue_wrap::engine::TryGetActorLocation(actor, at)) places.push_back(at);
    }
    if (!g_seenRead) fresh = false;   // those the world came with
    g_seenRead = true;
    if (fresh && !jammed && minute >= g_hushFrom && RR::Unit(g_rng) < kHushSpawnChance) {
        g_hushFrom = minute + kHushRestMin;
        Send(s, Kind::Hush, -1);
    }
    for (int i = 0; i < kSlots; ++i) {
        ue_wrap::FVector me{};
        Player& p = g_player[i];
        if (!RP::Of(i).on || !SS::About(i, me)) {
            p.beside = false;
            continue;
        }
        float least = 1e12f;
        for (const ue_wrap::FVector& at : places) least = (std::min)(least, std::hypot(at.X - me.X, at.Y - me.Y, at.Z - me.Z));
        const bool was = p.beside;
        p.beside = least < (was ? kCrackleFarCm : kCrackleNearCm);
        if (!p.beside || was || minute < p.crackleFrom || !Rested(i)) continue;
        if (RR::Unit(g_rng) >= kCrackleChance) continue;
        p.crackleFrom = minute + kCrackleRestMin;
        Send(s, Kind::Crackle, i);
    }
}

// A phrase of `slot` has ended: said where nothing is left of the radio, it may be answered.
void Answer(N::Session& s, int slot, int64_t minute) {
    ue_wrap::FVector at{};
    const RP::State r = RP::Of(slot);
    Player& p = g_player[slot];
    if (!r.on || !r.tower || r.loss < kAnswerLoss || !SS::About(slot, at)) {
        p.phrases = 0;
        return;
    }
    if (++p.phrases < 2 || minute < p.answerFrom || !Rested(slot) || RR::Unit(g_rng) >= kAnswerChance) return;
    p.phrases = 0;
    p.answerFrom = minute + kAnswerRestMin;
    Send(s, Kind::Answer, slot);
}

void HostTick(N::Session& s) {
    const ULONGLONG now = ::GetTickCount64();
    int64_t minute = 0;
    if (Drilled() || !RuleOn() || !Minutes(minute)) return;
    const bool jammed = s.RadioRelayState().Jammed();   // the air is dead: only a creature near still tells on itself
    for (int i = 0; i < kSlots; ++i) {
        Player& p = g_player[i];
        if (!p.spokeFrom || now - p.spokeLast < 1100) continue;   // the pause before an answer
        const bool phrase = p.spokeLast - p.spokeFrom >= 500;
        p.spokeFrom = 0;
        if (phrase && !jammed) Answer(s, i, minute);
    }
    if (now < g_nextLook) return;
    g_nextLook = now + 1000;
    LookAtCreatures(s, minute, jammed);
    if (jammed) return;
    ChooseHush(s, minute);
    if (g_echo.Due(minute, g_rng)) SendEcho(s);
}

}  // namespace

void Tick(N::Session& session, Playback& playback) {
    g_session = &session;
    static bool sTold = false;
    if (!sTold) {
        sTold = true;
        RP::SubscribeForbidden([](int slot) { g_store.Forget(slot); });
    }
    if (!g_rng) g_rng = static_cast<uint32_t>(::GetTickCount64()) * 2654435761u | 1u;
    if (!RuleOn()) g_store.ForgetAll();   // nothing is kept for what is switched off
    if (session.role() == N::Role::Host) HostTick(session);
    PlayTick(playback);
}

void OnFrame(int slot, const N::VoiceFramePayload& f) {
    if (slot < 0 || slot >= kSlots) return;
    const ULONGLONG now = ::GetTickCount64();
    if (RP::EchoAllowed(slot) && RuleOn()) g_store.Hear(slot, f, now);
    if ((f.flags & N::kVoiceFlagRadio) == 0 || (f.flags & N::kVoiceFlagStop) != 0) return;
    Player& p = g_player[slot];
    if (!p.spokeFrom) p.spokeFrom = now;
    p.spokeLast = now;
}

void OnHaunt(const N::RadioHauntPayload& p) { Play(p); }

void OnDisconnect() {
    g_store.ForgetAll();
    for (Player& p : g_player) p = Player{};
    g_now = Playing{};
    g_echo = RR::Clock{100, 200, kEchoChance, kEchoRise};
    g_hushFrom = 0;
    g_badDone = -1;
    g_seen.clear();
    g_seenRead = false;
    g_session = nullptr;
}

bool DrillSend(Kind kind, int voiceSlot) {
    N::Session* const s = g_session;
    if (!s || s->role() != N::Role::Host) return false;
    int who = -1;
    uint32_t first = 0;
    for (int i = 0; kind == Kind::Echo && who != voiceSlot; ++i)
        if (i == 200 || !g_store.Pick(::GetTickCount64(), 0, kEchoMaxMs, RR::Next(g_rng), who, first)) return false;
    return Send(*s, kind, -1, kind == Kind::Echo ? who : 0xFF, first) > 0;
}
uint32_t DrillPlayed(Kind kind) { return g_played[static_cast<int>(kind)]; }
int DrillKept(int slot) { return g_store.Kept(slot); }
bool DrillPlaying() { return g_now.on; }

}  // namespace coop::voice::radio_haunt
