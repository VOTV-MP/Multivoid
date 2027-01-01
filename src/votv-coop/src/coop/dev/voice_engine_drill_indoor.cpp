// coop/dev/voice_engine_drill_indoor.cpp -- the voice engine drill's radio_indoor arm; see coop/dev/voice_engine_drill.h.
// The game turns most sounds down indoors, by their sound class. The speaker (the first client) talks on the radio in spurts; the HOST
// reads its own master mix at the tone's frequency in three legs: under the open sky of the KPP gate; beside the base's bed with the game's
// Interface volume at zero, as a player's slider can set it; there again with the game's Master volume at zero too. In each: the BASELINE
// is the largest of 8 readings with no voice open, the LEVEL the median reading in frames 25..75 of two spurts. PASS when the level by the
// bed is at least half the one at the gate, and with no Master volume at most 5% of that by the bed or 4x the baseline; FAIL otherwise. A
// level at the gate under 4x its baseline, a room as loud as the bar, a failed move or a clock bound say INVALID. Reds, on the host:
// voice_class_off, voice_class_ui (the bed), voice_engine_gain_off (the Master volume).

#include "voice_engine_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/teleport_client.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_engine_play.h"

#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio_stream.h"
#include "ue_wrap/world/profile.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace N  = ue_wrap::profile::name;
namespace SS = coop::shelter_spot;
namespace VC = coop::voice_chat;
namespace VE = coop::voice::engine_play;

constexpr double   kStepBoundMs = 120000.0;
constexpr double   kSettleMs = 5000.0;       // after a move: the room's own fade, and the streaming around the place
constexpr double   kTailMs = 300.0;          // after a spurt's end its last frames play out
constexpr size_t   kBaselineReads = 8;
constexpr uint64_t kFromFrame = 25, kToFrame = 75;
constexpr int      kSpurts = 2;
constexpr size_t   kMinReads = 16;
constexpr double   kOverBaseline = 4.0;
constexpr double   kShare = 0.5;             // -6 dB: the radio signal drops and the static move a median less than this
constexpr double   kSilentShare = 0.05;
constexpr double   kArrivedCm = 300.0;

enum class Step { Wait, Move, Settle, Baseline, Level, Next };

struct Place { double baseline = 0, level = 0; };
struct State {
    Step step = Step::Wait;
    double stepMs = 0, closedMs = 0;
    bool uiSilenced = false;     // cl_ui's volume is the arm's zero; uiVolume goes back
    float uiVolume = 1.f;
    bool masterSilenced = false; // the profile's Master volume is the arm's zero, in memory; masterVolume goes back
    float masterVolume = 1.f;
    bool analysing = false, wasOpen = false, collecting = false;
    int place = 0;               // 0 the gate, 1 the bed, 2 the bed with no Master volume
    int spurts = 0;
    uint32_t spurtId = 0;
    std::vector<double> reads;
    ue_wrap::FVector stand{};
    Place at[3];
};
State g;

const char* PlaceName() { return g.place == 0 ? "the KPP gate" : g.place == 1 ? "the bed" : "the bed, Master volume 0"; }

void Go(Step s, double now) { g.step = s; g.stepMs = now; g.reads.clear(); }

double Median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0.0 : v[v.size() / 2];
}

bool StandsThere(void* player) {
    ue_wrap::FVector at{};
    return E::TryGetActorLocation(player, at) && std::hypot(at.X - g.stand.X, at.Y - g.stand.Y) <= kArrivedCm;
}

// Puts the host at the place and reads its position back.
bool MoveThere(void* player) {
    ue_wrap::FVector to{N::kKPPSpawnX, N::kKPPSpawnY, N::kKPPSpawnZ};
    if (g.place == 1) {
        const SS::Target t = SS::Choose(player);
        if (t.kind != SS::Kind::Bed) return false;
        to = {t.x, t.y, t.z};
    }
    coop::teleport_client::ApplyLocally({to.X, to.Y, to.Z, 0.f, 0.f, 0.f});
    g.stand = to;
    return StandsThere(player);
}

void Judge() {
    const Place &out = g.at[0], &in = g.at[1], &off = g.at[2];
    const double bar = kShare * out.level;
    const double silent = (std::max)(kSilentShare * in.level, kOverBaseline * off.baseline);
    if (out.level <= kOverBaseline * out.baseline) {
        Invalid("the radio reads %.3g at the gate, not over 4x its baseline %.3g", out.level, out.baseline);
    } else if (in.baseline >= bar) {
        Invalid("the room by the bed reads %.3g with no voice, as much as the bar %.3g", in.baseline, bar);
    } else if (g.place == 2 && silent >= bar) {
        Invalid("the room by the bed reads %.3g with no voice: a silent one cannot be told there", off.baseline);
    } else if (g.place == 2 && off.level > silent) {
        Fail("the radio still reads %.3g by the bed with the game's Master volume at zero, over %.3g (%.3g before)", off.level, silent, in.level);
    } else if (g.place == 2) {
        Pass("the radio reads %.3g by the bed, %.0f%% of its %.3g at the gate, and %.3g with the game's Master volume at zero", in.level,
             100.0 * in.level / out.level, out.level, off.level);
    } else {
        Fail("the radio reads %.3g by the bed, %.1f%% of its %.3g at the gate (baselines %.3g, %.3g)", in.level, 100.0 * in.level / out.level,
             out.level, in.baseline, out.baseline);
    }
}

}  // namespace

void IndoorHostTick(coop::net::Session& session) {
    if (!ToneAgreed()) return;
    const double now = NowMs();
    if (g.step != Step::Wait && now - g.stepMs > kStepBoundMs)
        return Invalid("a step at %s did not end within %.0f s", PlaceName(), kStepBoundMs / 1000.0);
    void* const player = coop::players::Registry::Get().Local();
    if (!player) return;
    if (g.step == Step::Wait) {
        if (!VC::Enabled() || !session.IsSlotWorldReady(kSpeakerSlot)) return;
        if (!VC::ThroughGame()) return Invalid("voice.through_game is off: this arm measures the engine voice");
        g.analysing = E::StartMasterAnalysis(player);
        if (!g.analysing) return Invalid("the master submix's spectral analysis did not start");
        return Go(Step::Move, now);
    }

    const VE::ChannelStatus st = VE::StatusOf(coop::voice::MouthOf(kSpeakerSlot));
    if (g.wasOpen && !st.open) g.closedMs = now;
    g.wasOpen = st.open;
    float m = 0.f;
    const bool have = E::ReadMasterMagnitude(player, ToneHz(), m);

    switch (g.step) {
    case Step::Move:
        if (g.place == 2) {
            g.masterSilenced = ue_wrap::profile::ReadSettingsMasterVolume(g.masterVolume) && ue_wrap::profile::SetSettingsMasterVolume(0.f);
            if (!g.masterSilenced) return Invalid("the game's Master volume could not be set");
            return Go(Step::Settle, now);
        }
        if (!MoveThere(player)) return Invalid("the host could not be put at %s", PlaceName());
        if (g.place == 1) {
            if (!E::GetSoundClassVolume(L"cl_ui", g.uiVolume)) return Invalid("the volume of the game's cl_ui did not read");
            g.uiSilenced = E::SetSoundClassVolume(L"cl_ui", 0.f);
            if (!g.uiSilenced) return Invalid("the volume of the game's cl_ui could not be set");
        }
        Go(Step::Settle, now);
        return;
    case Step::Settle:
        if (now - g.stepMs >= kSettleMs) Go(Step::Baseline, now);
        return;
    case Step::Baseline:
        if (!have || st.open || now - g.closedMs < kTailMs) return;
        g.reads.push_back(m);
        if (g.reads.size() < kBaselineReads) return;
        g.at[g.place].baseline = *std::max_element(g.reads.begin(), g.reads.end());
        g.spurtId = st.spurtsOpened;   // a spurt already open is not judged
        g.spurts = 0;
        g.collecting = false;
        Go(Step::Level, now);
        return;
    case Step::Level:
        if (!g.collecting) {
            if (!st.open || st.spurtsOpened <= g.spurtId) return;
            if (!st.radioSpurt) return Invalid("the speaker's spurt is not a radio one: voice_radio_hold is not set on its peer");
            g.spurtId = st.spurtsOpened;
            g.collecting = true;
        }
        if (have && st.open && st.spurtFrames >= kFromFrame && st.spurtFrames <= kToFrame) g.reads.push_back(m);
        if (st.open && st.spurtFrames <= kToFrame) return;
        g.collecting = false;
        if (++g.spurts < kSpurts) return;
        if (g.reads.size() < kMinReads) return Invalid("only %zu readings of the radio at %s", g.reads.size(), PlaceName());
        if (!StandsThere(player)) return Invalid("the host was moved from %s while it listened", PlaceName());
        g.at[g.place].level = Median(g.reads);
        Info("%s: the radio reads %.3g over %zu readings, the place's own sound %.3g", PlaceName(), g.at[g.place].level, g.reads.size(),
             g.at[g.place].baseline);
        Go(Step::Next, now);
        return;
    case Step::Next:
        // The bed's level is judged as soon as it is known: only a pass there goes on to the last leg.
        if (g.place == 0 && g.at[0].level <= kOverBaseline * g.at[0].baseline) return Judge();
        if (g.place == 2 || (g.place == 1 && g.at[1].level < kShare * g.at[0].level)) return Judge();
        ++g.place;
        Go(Step::Move, now);
        return;
    default:
        return;
    }
}

void IndoorRestore() {
    if (g.masterSilenced) ue_wrap::profile::SetSettingsMasterVolume(g.masterVolume);
    g.masterSilenced = false;
    if (g.uiSilenced) E::SetSoundClassVolume(L"cl_ui", g.uiVolume);
    g.uiSilenced = false;
    if (!g.analysing) return;
    g.analysing = false;
    if (void* const player = coop::players::Registry::Get().Local()) E::StopMasterAnalysis(player);
}

void IndoorReset() {
    IndoorRestore();
    g = State{};
}

}  // namespace coop::dev::voice_engine_drill::detail
