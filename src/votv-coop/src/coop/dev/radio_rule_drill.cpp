// coop/dev/radio_rule_drill.cpp -- see coop/dev/radio_rule_drill.h. The three scripts, the words the peers pass by drill markers
// and the counts a judge takes. The walk beyond the voice range is the voice engine drill's (voice_engine_drill_walk.cpp).

#include "coop/dev/radio_rule_drill.h"

#include "voice_engine_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/voice_engine_play.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace coop::dev::radio_rule_drill {
namespace {

namespace CR  = coop::config_registry;
namespace DM  = coop::dev::drill_marker;
namespace E   = ue_wrap::engine;
namespace RV  = coop::rig_verdict;
namespace VC  = coop::voice_chat;
namespace VE  = coop::voice::engine_play;
namespace VED = coop::dev::voice_engine_drill::detail;

constexpr const char* kTag = "radio-rule";
constexpr DM::Tag  kMarker = DM::Tag::kRadioRule;
constexpr int      kSlotHost = 0;
constexpr int      kSlotA = 1;
constexpr int      kSlotB = 2;
constexpr int      kFrames = 50;               // one burst
constexpr double   kRangeCm = 1500.0;          // the voice range the host sets for the session
constexpr float    kHeardGainMin = 0.1f;       // near: a voice inside the range plays above this
constexpr double   kNearMaxCm = 1200.0;        // near: farther, the linear falloff nears kHeardGainMin by itself
constexpr float    kFloorGainMax = 0.002f;     // far: a voice beyond the range plays at the volume floor
constexpr uint32_t kStepMs = 90000;            // a step's bound: INVALID only
constexpr uint32_t kWalkMs = 200000;           // the walk beyond the range
constexpr uint32_t kBootMs = 420000;           // the step that waits for the two clients
constexpr uint32_t kBeatMs = 20000;            // a waiting peer says so, so the rig reads the drill as alive

enum class Role : uint8_t { Host, A, B, None };
enum class Leg : uint16_t { None, Near, Far, Marked, HostMarked, On };   // the five bursts, numbered 1 to 5
enum class Code : uint8_t { Go = 1, End, Ready, Done, Fail, Invalid };
enum class Why : uint8_t { None, WrongMode, Silent, Short, NoSpurt, OwnRadio };
enum class Step : uint8_t { Arm, Range, Near, Walk, Far, Marked, HostMarked, On };
enum class Reading : uint8_t { Waiting, Pass, Fail, Invalid };

// What a judge counted as of its last judged burst.
struct Base {
    coop::voice::ChannelCounts counts;
    VE::ChannelStatus status;
    uint32_t cleared = 0;   // the host: the radio flags its relay has cleared
};

struct State {
    coop::net::Session* session = nullptr;
    Role role = Role::None;
    Base base[2];              // by speaker slot: the host's voice and A's
    uint64_t stepAt = 0;
    uint64_t beatAt = 0;
    bool over = false;         // this peer's script has ended
    // HOST
    Step step = Step::Arm;
    bool ready[4] = {};        // by role
    uint32_t done[4] = {};     // the legs each client has finished, a bit per leg
    bool marking = false;      // its own capture is set against the rule
    bool walking = false;
    VED::Plan plan;
    // CLIENT
    bool armed = false;
    Leg go = Leg::None;        // the leg announced and not finished
    bool bursting = false;     // A: its burst is running
    bool ownRadio = false;     // A: its own line read (radio) during the burst
};
State g;

std::atomic<bool> g_hosting{false};
std::atomic<bool> g_joined{false};
bool g_on = false;
uint32_t g_read = 0;   // the markers consumed

const char* RoleName(Role r) {
    return r == Role::Host ? "H" : r == Role::A ? "A" : r == Role::B ? "B" : "?";
}

const char* LegName(Leg leg) {
    switch (leg) {
    case Leg::Near:       return "1 near";
    case Leg::Far:        return "2 far";
    case Leg::Marked:     return "3 a client marks against the rule";
    case Leg::HostMarked: return "4 the host marks against the rule";
    case Leg::On:         return "5 the rule on again";
    default:              return "none";
    }
}

const char* WhyText(Why why) {
    switch (why) {
    case Why::WrongMode: return "a frame of the burst came in the wrong mode";
    case Why::Silent:    return "the burst ended and nothing of it arrived";
    case Why::Short:     return "part of the burst was lost";
    case Why::NoSpurt:   return "the burst did not play in one 2D radio spurt";
    case Why::OwnRadio:  return "the speaker's own line read (radio) with the rule off";
    default:             return "no reason";
    }
}

uint32_t Token(Code code, Leg leg, Why why) {
    return (static_cast<uint32_t>(g.role) << 24) | (static_cast<uint32_t>(code) << 16) |
           (static_cast<uint32_t>(leg) << 8) | static_cast<uint32_t>(why);
}

void ToHost(Code code, Leg leg, Why why = Why::None) { DM::Send(*g.session, kMarker, Token(code, leg, why)); }

void ToClients(Code code, Leg leg) {
    for (int slot = kSlotA; slot <= kSlotB; ++slot)
        if (coop::roster_ledger::Get(slot).occupied()) DM::SendToSlot(*g.session, slot, kMarker, Token(code, leg, Why::None));
}

bool RowReachesAll() { return coop::config::ResolveFlag(CR::rows::voice_radio_reach_all); }

// ---- the host's endings -------------------------------------------------------------------------------------------

// The first verdict is the run's: said at once, then the clients are told to stop.
void HostEnd(RV::Outcome how, const std::string& why) {
    if (g.over) return;
    g.over = true;
    VED::WalkReset();
    if (g.marking) VC::DrillCaptureReach(RowReachesAll());
    g.marking = false;
    RV::Say(kTag, how, "%s", why.c_str());
    ToClients(Code::End, Leg::None);
}

void Fail(const std::string& why) { HostEnd(RV::Outcome::Fail, why); }
void Invalid(const std::string& why) { HostEnd(RV::Outcome::Invalid, why); }

// ---- the counts a judge takes -------------------------------------------------------------------------------------

void TakeBase(int slot) {
    Base& b = g.base[slot];
    b.counts = VC::DrillCountsOf(slot);
    b.status = VE::StatusOf(coop::voice::MouthOf(slot));
    b.cleared = g.session->RadioRelayState().Unflagged();
}

// The burst of the speaker in `slot` since the base: a frame in the wrong mode fails it at once, and its stop marker decides it.
Reading Judge(int slot, bool radio, Why& why, char (&measured)[96]) {
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(slot);
    const unsigned long long radioN = c.radioFrames - g.base[slot].counts.radioFrames;
    const unsigned long long normalN = c.otherFrames - g.base[slot].counts.otherFrames;
    std::snprintf(measured, sizeof(measured), "%llu as radio, %llu as a normal voice", radioN, normalN);
    if ((radio ? normalN : radioN) > 0) {
        why = Why::WrongMode;
        return Reading::Fail;
    }
    if (c.stops == g.base[slot].counts.stops) return Reading::Waiting;
    const unsigned long long right = radio ? radioN : normalN;
    if (right == 0) {
        why = Why::Silent;
        return Reading::Fail;
    }
    if (right != kFrames) {
        why = Why::Short;
        return Reading::Invalid;
    }
    return Reading::Pass;
}

// The engine voice played the whole burst as one radio spurt, 2D. Asked only with voice.through_game on.
bool RadioSpurtOf(int slot) {
    const VE::ChannelStatus st = VE::StatusOf(coop::voice::MouthOf(slot));
    return st.radioSpurt && !st.attached && st.radioFrames - g.base[slot].status.radioFrames == kFrames &&
           st.spurtsOpened - g.base[slot].status.spurtsOpened == 1;
}

// ---- the host -----------------------------------------------------------------------------------------------------

void* PuppetActor(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const actor = rp ? rp->GetActor() : nullptr;
    return actor && ue_wrap::reflection::IsLive(actor) ? actor : nullptr;
}

bool Distance(void* a, void* b, double& dist) {
    ue_wrap::FVector pa{}, pb{};
    if (!E::TryGetActorLocation(a, pa) || !E::TryGetActorLocation(b, pb)) return false;
    dist = std::sqrt(static_cast<double>(pb.X - pa.X) * (pb.X - pa.X) + static_cast<double>(pb.Y - pa.Y) * (pb.Y - pa.Y) +
                     static_cast<double>(pb.Z - pa.Z) * (pb.Z - pa.Z));
    return true;
}

void Next(Step step) {
    g.step = step;
    g.stepAt = g.beatAt = ::GetTickCount64();
}

void StartLeg(Leg leg, Step step) {
    Next(step);
    UE_LOGI("radio_rule_drill: H leg %s", LegName(leg));
    ToClients(Code::Go, leg);
}

bool Finished(Role who, Leg leg) { return (g.done[static_cast<int>(who)] & (1u << static_cast<int>(leg))) != 0; }
bool BothFinished(Leg leg) { return Finished(Role::A, leg) && Finished(Role::B, leg); }

// A leg in which A speaks: true once the host's own counts and both clients' words are in and all of them hold.
bool HostJudges(Leg leg) {
    const bool radio = leg == Leg::On;
    const uint32_t cleared = g.session->RadioRelayState().Unflagged() - g.base[kSlotA].cleared;
    const uint32_t wantCleared = leg == Leg::Marked ? kFrames : 0;
    const std::string at = std::string("leg ") + LegName(leg) + " at H: ";
    if (cleared > wantCleared) {
        Fail(at + "the host cleared " + std::to_string(cleared) + " radio flag(s), not " +
             std::to_string(wantCleared) + ": the speaker marked a voice its own rule forbids, or the relay kept a rule "
             "that is on again as off");
        return false;
    }
    Why why = Why::None;
    char measured[96];
    const Reading r = Judge(kSlotA, radio, why, measured);
    if (r == Reading::Fail) Fail(at + WhyText(why) + " (" + measured + ")");
    if (r == Reading::Invalid) Invalid(at + WhyText(why) + " (" + measured + ")");
    if (r != Reading::Pass || !BothFinished(leg)) return false;
    if (cleared != wantCleared) {
        Invalid(at + "the host cleared " + std::to_string(cleared) + " radio flags, not " + std::to_string(wantCleared) +
                ": the client's mark did not reach it");
        return false;
    }
    const VE::ChannelStatus st = VE::StatusOf(coop::voice::MouthOf(kSlotA));
    const bool positional = !st.radioSpurt && st.attached;
    char heard[96];
    std::snprintf(heard, sizeof(heard), " (attached %d, radio spurt %d, gain %.4f)", st.attached ? 1 : 0, st.radioSpurt ? 1 : 0,
                  st.gain);
    if (leg == Leg::Near && !(positional && st.gain >= kHeardGainMin)) {
        Fail(at + "the voice in range did not play from the speaker's body, loud enough to hear" + heard);
        return false;
    }
    if (leg == Leg::Far && !(positional && st.gain <= kFloorGainMax)) {
        Fail(at + "the voice beyond the range did not play from the speaker's body at the volume floor" + heard);
        return false;
    }
    if (leg == Leg::On && !RadioSpurtOf(kSlotA)) {
        Fail(at + WhyText(Why::NoSpurt) + heard);
        return false;
    }
    UE_LOGI("radio_rule_drill: H leg %s holds: %s, %u flag(s) cleared, gain %.4f", LegName(leg), measured, cleared, st.gain);
    TakeBase(kSlotA);
    return true;
}

void HostArm() {
    coop::net::Session& s = *g.session;
    if (!g.ready[static_cast<int>(Role::A)] || !g.ready[static_cast<int>(Role::B)]) return;
    if (!s.IsSlotWorldReady(kSlotA) || !s.IsSlotWorldReady(kSlotB) || !VC::Enabled()) return;
    if (!coop::players::Registry::Get().Local() || !PuppetActor(kSlotA)) return;
    if (RowReachesAll()) {
        Invalid("the run must carry voice.radio_reach_all=0 on the host before the launch");
        return;
    }
    if (!VC::ThroughGame()) {
        Invalid("voices do not play through the game's sound, so the near leg has no gain to read");
        return;
    }
    std::string why;
    if (!coop::dev::voice_engine_drill::detail::MasterFull(why)) {
        Invalid(why);
        return;
    }
    coop::config::SetForSession(CR::rows::voice_distance_cm, "1500");
    coop::config::SetForSession(CR::rows::voice_radio_walkie, "0");   // nobody here carries a walkie-talkie
    Next(Step::Range);
}

void HostRange() {
    if (std::fabs(static_cast<double>(VC::RangeCm()) - kRangeCm) > 0.5) return;
    void* const self = coop::players::Registry::Get().Local();
    void* const speaker = PuppetActor(kSlotA);
    double dist = 0;
    if (!self || !speaker || !Distance(self, speaker, dist)) return;
    if (dist >= kNearMaxCm) {
        Invalid("the host stands " + std::to_string(static_cast<int>(dist)) + " cm from the speaker, too far for the near leg");
        return;
    }
    TakeBase(kSlotA);
    StartLeg(Leg::Near, Step::Near);
}

// The walk beyond the range: a bearing with a route to a point inside the range and one beyond it, then the director's walk.
void HostWalk() {
    void* const self = coop::players::Registry::Get().Local();
    void* const speaker = PuppetActor(kSlotA);
    if (!self || !speaker) return;
    if (!g.walking) {
        const VED::PlanState plan = VED::PlanStep(self, speaker, kRangeCm, g.plan);
        if (plan == VED::PlanState::None) Invalid("no bearing from the speaker has a route out of the voice range");
        if (plan != VED::PlanState::Ready) return;
        VED::WalkStart(g.plan.out);
        g.walking = true;
        return;
    }
    const int walk = VED::WalkState();
    if (walk == 2) Invalid("the walk beyond the voice range failed");
    double dist = 0;
    if (walk != 1 || !Distance(self, speaker, dist)) return;
    if (dist < kRangeCm) {
        Invalid("the host stands " + std::to_string(static_cast<int>(dist)) + " cm from the speaker, inside the range");
        return;
    }
    UE_LOGI("radio_rule_drill: H stands %.0f cm from the speaker, beyond the %.0f cm range", dist, kRangeCm);
    TakeBase(kSlotA);
    StartLeg(Leg::Far, Step::Far);
}

// The host speaks against its own rule; the two clients judge.
void HostSpeaks() {
    if (!VC::DrillBurstIdle()) return;
    if (g.marking) {
        VC::DrillCaptureReach(RowReachesAll());
        g.marking = false;
    }
    if (!BothFinished(Leg::HostMarked)) return;
    const uint32_t cleared = g.session->RadioRelayState().Unflagged() - g.base[kSlotA].cleared;
    if (cleared != kFrames) {   // the clients heard normal voices: were they normal because the host's own marks were cleared?
        Invalid("leg " + std::string(LegName(Leg::HostMarked)) + ": the host cleared " + std::to_string(cleared) +
                " of its own radio flags, not " + std::to_string(kFrames) + ": its marks did not reach the relay");
        return;
    }
    UE_LOGI("radio_rule_drill: H leg %s holds at both clients", LegName(Leg::HostMarked));
    TakeBase(kSlotA);
    coop::config::SetForSession(CR::rows::voice_radio_reach_all, "1");
    StartLeg(Leg::On, Step::On);
}

const char* StepWaits() {
    switch (g.step) {
    case Step::Arm:        return "A and B to be ready";
    case Step::Range:      return "the voice range of 1500 cm";
    case Step::Near:       return "the burst of leg 1 and both clients' words";
    case Step::Walk:       return "the walk beyond the range";
    case Step::Far:        return "the burst of leg 2 and both clients' words";
    case Step::Marked:     return "the burst of leg 3 and both clients' words";
    case Step::HostMarked: return "both clients' words on the host's burst";
    case Step::On:         return "the burst of leg 5 and both clients' words";
    }
    return "?";
}

void HostTick() {
    const uint64_t bound = g.step == Step::Arm ? kBootMs : g.step == Step::Walk ? kWalkMs : kStepMs;
    if (::GetTickCount64() - g.stepAt > bound) {
        Invalid(std::string("waited for ") + StepWaits());
        return;
    }
    switch (g.step) {
    case Step::Arm:        HostArm(); return;
    case Step::Range:      HostRange(); return;
    case Step::Near:       if (HostJudges(Leg::Near)) Next(Step::Walk); return;
    case Step::Walk:       HostWalk(); return;
    case Step::Far:        if (HostJudges(Leg::Far)) StartLeg(Leg::Marked, Step::Marked); return;
    case Step::Marked:
        if (!HostJudges(Leg::Marked)) return;
        VC::DrillCaptureReach(true);   // the host marks against its own rule
        g.marking = true;
        StartLeg(Leg::HostMarked, Step::HostMarked);
        VC::DrillBurst(kFrames, coop::voice::Burst::Radio);
        return;
    case Step::HostMarked: HostSpeaks(); return;
    case Step::On:
        if (HostJudges(Leg::On))
            HostEnd(RV::Outcome::Pass, "the radio key carried as a normal voice with the rule off, against a client and the host "
                                       "that marked it, and as a radio with the rule on");
        return;
    }
}

// ---- the clients --------------------------------------------------------------------------------------------------

// A client's word on what it found wrong: the host decides the run with it, and this client does nothing more.
void Report(Code code, Why why, const char* measured) {
    UE_LOGI("radio_rule_drill: %s leg %s: %s (%s)", RoleName(g.role), LegName(g.go), WhyText(why), measured);
    ToHost(code, g.go, why);
    g.over = true;
}

void LegDone() {
    ToHost(Code::Done, g.go);
    g.go = Leg::None;
}

// A, once armed: its own row reads what the leg is about, and its capture with it, before it speaks.
void Speak() {
    if (!g.bursting) {
        const bool on = g.go == Leg::On;
        if (RowReachesAll() != on || VC::DrillCaptureReaches() != on) return;
        if (g.go == Leg::Marked) VC::DrillCaptureReach(true);   // a client that ignores the rule
        g.ownRadio = false;
        VC::DrillBurst(kFrames, coop::voice::Burst::Radio);
        g.bursting = true;
        UE_LOGI("radio_rule_drill: A leg %s: speaks %d frames on the radio key", LegName(g.go), kFrames);
        return;
    }
    if (VC::LocalHudIcon() == VC::VoiceIcon::Radio) g.ownRadio = true;
    if (!VC::DrillBurstIdle()) return;
    g.bursting = false;
    if (g.go == Leg::Marked) VC::DrillCaptureReach(RowReachesAll());
    if ((g.go == Leg::Near || g.go == Leg::Far) && g.ownRadio) Report(Code::Fail, Why::OwnRadio, "the voice line");
    else LegDone();
}

// B, and A for the host's burst.
void Listen() {
    const int slot = g.go == Leg::HostMarked ? kSlotHost : kSlotA;
    const bool radio = g.go == Leg::On;
    Why why = Why::None;
    char measured[96];
    const Reading r = Judge(slot, radio, why, measured);
    if (r == Reading::Waiting) return;
    if (r != Reading::Pass) {
        Report(r == Reading::Fail ? Code::Fail : Code::Invalid, why, measured);
        return;
    }
    if (radio && VC::ThroughGame() && !RadioSpurtOf(slot)) {
        Report(Code::Fail, Why::NoSpurt, measured);
        return;
    }
    UE_LOGI("radio_rule_drill: %s leg %s holds: %s", RoleName(g.role), LegName(g.go), measured);
    TakeBase(slot);
    LegDone();
}

void ClientTick() {
    if (!g.armed) {
        if (!VC::Enabled()) return;
        if (g.role == Role::A && (RowReachesAll() || VC::DrillCaptureReaches())) return;   // A's row from the host reads off
        TakeBase(kSlotHost);
        TakeBase(kSlotA);
        g.armed = true;
        ToHost(Code::Ready, Leg::None);
        UE_LOGI("radio_rule_drill: %s ready", RoleName(g.role));
        return;
    }
    if (g.go == Leg::None) return;
    if (g.role == Role::A && g.go != Leg::HostMarked) Speak();
    else Listen();
}

// ---- the markers --------------------------------------------------------------------------------------------------

void Drain() {
    for (const uint32_t count = DM::Count(kMarker); g_read < count; ++g_read) {
        const uint32_t token = DM::TokenAt(kMarker, g_read);
        const Role from = static_cast<Role>((token >> 24) & 0xFF);
        const Code code = static_cast<Code>((token >> 16) & 0xFF);
        const Leg leg = static_cast<Leg>((token >> 8) & 0xFF);
        const Why why = static_cast<Why>(token & 0xFF);
        if (g.role == Role::Host) {
            if (from != Role::A && from != Role::B) continue;
            const int who = static_cast<int>(from);
            if (code == Code::Ready) g.ready[who] = true;
            else if (code == Code::Done) g.done[who] |= 1u << static_cast<int>(leg);
            else if (code == Code::Fail) Fail(std::string("leg ") + LegName(leg) + " at " + RoleName(from) + ": " + WhyText(why));
            else if (code == Code::Invalid) Invalid(std::string("leg ") + LegName(leg) + " at " + RoleName(from) + ": " + WhyText(why));
        } else if (from == Role::Host) {
            if (code == Code::Go) {
                g.go = leg;
                g.bursting = false;
            } else if (code == Code::End && !g.over) {
                g.over = true;
                if (g.role == Role::A) VC::DrillCaptureReach(RowReachesAll());
                UE_LOGI("radio_rule_drill: %s the host ended the run", RoleName(g.role));
            }
        }
    }
}

// The host once its session is up, a client once its join is over and its slot says which of the two it is.
void Choose() {
    if (g.role != Role::None) return;
    if (g_hosting.load()) {
        g.role = Role::Host;
    } else if (g_joined.load()) {
        const int slot = coop::players::Registry::Get().LocalPeerId();
        if (slot != kSlotA && slot != kSlotB) return;
        g.role = slot == kSlotA ? Role::A : Role::B;
    } else {
        return;
    }
    g.stepAt = g.beatAt = ::GetTickCount64();
    UE_LOGI("radio_rule_drill: %s starts", RoleName(g.role));
}

void Beat() {
    const uint64_t now = ::GetTickCount64();
    if (now - g.beatAt <= kBeatMs) return;
    g.beatAt = now;
    UE_LOGI("radio_rule_drill: %s still waits for %s", RoleName(g.role),
            g.role == Role::Host ? StepWaits() : g.go == Leg::None ? "the host's next leg" : LegName(g.go));
}

}  // namespace

void OnMilestone(const char* milestone) {
    const std::string_view m(milestone);
    if (m == "hosting") g_hosting.store(true);
    if (m == "joined") g_joined.store(true);
}

void Install() {
    g_on = coop::config::ResolveFlag(CR::rows::radio_rule_drill);
    if (g_on) DM::Enable();
}

void Tick(coop::net::Session* session) {
    if (!g_on || !session) return;
    g.session = session;
    Choose();
    if (g.role == Role::None) return;
    // A client reads the host's words before it acts. The host reads its own counts before a client's words, so a frame it
    // received in the wrong way decides the run by what it counted.
    if (g.role != Role::Host) Drain();
    if (g.over) return;
    Beat();
    if (g.role != Role::Host) {
        ClientTick();
        return;
    }
    HostTick();
    if (!g.over) Drain();
}

}  // namespace coop::dev::radio_rule_drill
