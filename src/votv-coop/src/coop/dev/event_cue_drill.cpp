// coop/dev/event_cue_drill.cpp -- see coop/dev/event_cue_drill.h. The frame: the peers' handshake, the host's act, the
// client's wait for the cue and its read, and the verdicts. The arms are in event_cue_drill_arms.cpp.

#include "coop/dev/event_cue_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/event_cue_drill_detail.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::event_cue_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace PS = harness::autotest::peer_signal;
namespace N  = coop::net;
namespace D  = detail;
using D::Arm;
using D::Step;

constexpr const char* kHead = "[EVENT-CUE-DRILL] ";
constexpr uint64_t kBoundMs = 120000;         // INVALID bound of a phase: an event that did not come
constexpr uint64_t kRejoinBoundMs = 420000;   // the rejoin's: the client's process is killed, started and joined again
constexpr uint64_t kTryEveryMs = 500;         // the pace of a look for an actor the world has not placed yet
constexpr uint64_t kAgainMs = 1000;           // what the host repeats while it waits, once a second
constexpr uint64_t kRemarkMs = 2000;          // the host says its expectation again while the rejoined client may be reading

struct Chosen {
    Arm arm = Arm::Off;
    bool join = false;
    const char* tag = "event-cue-off";
};

Chosen Choose() {
    static const Chosen c = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::event_cue_drill);
        struct Row { const char* name; Arm arm; bool join; };
        static const Row rows[] = {
            {"host_event", Arm::HostEvent, false}, {"tower_ship", Arm::TowerShip, false}, {"obelisk", Arm::Obelisk, false},
            {"borg", Arm::Borg, false}, {"sirenpost", Arm::SirenPost, false}, {"wanderer", Arm::Wanderer, false},
            {"ghost", Arm::Ghost, false}, {"ufo_show", Arm::UfoShow, false}, {"saucer", Arm::Saucer, false},
            {"wisp", Arm::Wisp, false}, {"trifo", Arm::Trifo, false}, {"box", Arm::Box, false},
            {"wanderer_refuse", Arm::WandererRefuse, false}, {"saucer_refuse", Arm::SaucerRefuse, false},
            {"fridge", Arm::Fridge, false}, {"fridge_quiet", Arm::FridgeQuiet, false}, {"skeleton", Arm::Skeleton, false},
            {"saucer_tank", Arm::SaucerTank, false}, {"saucer_boar", Arm::SaucerBoar, false},
            {"chipper", Arm::Chipper, false}, {"shutter", Arm::Shutter, false}, {"shutter_ask", Arm::ShutterAsk, false},
            {"join", Arm::TowerShip, true}, {"join_tower_ship", Arm::TowerShip, true},
            {"join_host_event", Arm::HostEvent, true}, {"join_sirenpost", Arm::SirenPost, true}, {"join_borg", Arm::Borg, true},
            {"join_wanderer", Arm::Wanderer, true}, {"join_fridge", Arm::Fridge, true}, {"join_skeleton", Arm::Skeleton, true},
            {"join_chipper", Arm::Chipper, true},
        };
        static char tag[64];
        for (const Row& r : rows)
            if (v == r.name) {
                std::snprintf(tag, sizeof(tag), "event-cue-%s", r.name);
                return Chosen{r.arm, r.join, tag};
            }
        return Chosen{};
    }();
    return c;
}

bool g_begun = false;
bool g_ended = false;
const char* g_phase = "the arrival of the other peer";
uint64_t g_phaseAt = 0;
uint64_t g_boundMs = kBoundMs;
int g_stage = 0;
int g_tries = 0;
uint64_t g_nextTryAt = 0;
uint64_t g_nextRemarkAt = 0;
uint64_t g_nextAgainAt = 0;
bool g_upSaid = false;
std::string g_expect;   // HOST: what it said it expects

uint64_t Now() { return ::GetTickCount64(); }
bool IsHost() { return coop::roster::LocalIsHost(); }
const char* Who() { return IsHost() ? "the host" : "the client"; }

void Enter(const char* phase, uint64_t boundMs = kBoundMs) {
    g_phase = phase;
    g_phaseAt = Now();
    g_boundMs = boundMs;
}

// Ends this peer's drill with a verdict, and tells the other, who ends without one.
void Decide(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    g_ended = true;
    const char kind = o == RV::Outcome::Pass ? 'P' : o == RV::Outcome::Fail ? 'F' : 'I';
    PS::Mark("end", std::string(1, kind) + " " + text);
    RV::Say(Choose().tag, o, "%s", text);
}

bool Over() {
    if (g_ended) return true;
    std::string text;
    if (PS::Peek("end", text) && !text.empty()) {
        g_ended = true;
        UE_LOGI("%sthe run was ended by the other peer: %s", kHead, text.c_str());
    }
    return g_ended;
}

bool Overdue() {
    if (Now() - g_phaseAt <= g_boundMs) return false;
    Decide(RV::Outcome::Invalid, "%s: no event within %llu s on %s", g_phase, static_cast<unsigned long long>(g_boundMs / 1000),
           Who());
    return true;
}

bool WorldUp(N::Session& s) {
    if (!coop::players::Registry::Get().Local()) return false;
    if (IsHost()) return s.IsSlotWorldReady(1);
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool Arrive(N::Session& s) {
    if (g_begun) return !Over();
    if (!WorldUp(s)) return false;
    if (!PS::Begin(Choose().tag)) {   // says its own INVALID line
        g_ended = true;
        return false;
    }
    g_begun = true;
    Enter("the other peer's arrival");
    UE_LOGI("%sarmed on %s, arm %s", kHead, Who(), Choose().tag);
    return true;
}

// ---- the host's half ----------------------------------------------------------------------------

// A step that is not done yet is tried again at the next pace, up to the arm's tries; one that cannot hold ends INVALID.
bool Paced() {
    if (Now() < g_nextTryAt) return false;
    g_nextTryAt = Now() + kTryEveryMs;
    return true;
}

bool Retry(Step st, const std::string& why) {
    if (st == Step::Invalid) {
        Decide(RV::Outcome::Invalid, "%s", why.c_str());
        return true;
    }
    if (st == Step::Wait && ++g_tries >= D::MaxTries(Choose().arm))
        Decide(RV::Outcome::Invalid, "the world holds nothing for the %s arm to act on", Choose().tag);
    return st != Step::Done || g_ended;
}

void HostTick() {
    const Chosen c = Choose();
    std::string text, why;
    switch (g_stage) {
    case 0: {   // the client's arrival, then the expectation
        if (!PS::Peek("up", text)) { Overdue(); return; }
        if (!Paced()) return;
        if (Retry(D::HostPrepare(c.arm, c.join, g_expect, why), why)) return;
        PS::Mark("expect", g_expect);
        UE_LOGI("%sthe host expects '%s'", kHead, g_expect.c_str());
        g_stage = 1;
        g_tries = 0;
        Enter("the client's arming");
        return;
    }
    case 1:   // the client armed: the act
        if (!PS::Peek("armed", text)) { Overdue(); return; }
        if (!Paced()) return;
        if (Retry(D::HostAct(c.arm, text, why), why)) return;
        if (D::IsClientOriginated(c.arm)) PS::Mark("go", "go");   // the client's act waits for the host's readiness
        UE_LOGI("%sthe host acted", kHead);
        g_stage = 2;
        Enter("the cue's effect on the client");
        return;
    case 2:
        if (!PS::Peek("got", text)) { Overdue(); return; }
        if (D::IsClientOriginated(c.arm)) {   // the client's act, and the effect of it that the host reads in its own world
            if (!D::HostHolds(c.arm, why)) { Overdue(); return; }
            Decide(RV::Outcome::Pass, "%s; %s", text.c_str(), why.c_str());
            return;
        }
        if (!c.join) {
            Decide(RV::Outcome::Pass, "the client shows the effect: %s", text.c_str());
            return;
        }
        UE_LOGI("%sthe client shows the effect (%s): waiting for its rejoined life", kHead, text.c_str());
        g_stage = 3;
        Enter("the rejoined client's join", kRejoinBoundMs);
        return;
    default:
        // The rejoined client reads the expectation again: its first life's marks are older than its own start.
        if (Now() >= g_nextRemarkAt) {
            g_nextRemarkAt = Now() + kRemarkMs;
            PS::Mark("expect2", g_expect);
        }
        if (Now() >= g_nextAgainAt) {
            g_nextAgainAt = Now() + kAgainMs;
            D::HostAgain(c.arm, true);
        }
        if (!PS::Peek("join_got", text)) { Overdue(); return; }
        Decide(RV::Outcome::Pass, "the client rejoined and the host's state was shown within its join: %s", text.c_str());
        return;
    }
}

// ---- the client's half --------------------------------------------------------------------------

// Reads the expectation and the baselines, then says it is armed.
void Arming(const char* markName) {
    const Chosen c = Choose();
    std::string text, why;
    if (!g_upSaid && std::string(markName) == "expect") {
        PS::Mark("up", "up");
        g_upSaid = true;
    }
    if (!PS::Peek(markName, text)) { Overdue(); return; }
    if (!D::ParseExpect(text)) { Decide(RV::Outcome::Invalid, "the host's expectation '%s' does not read", text.c_str()); return; }
    const Step st = D::ClientArm(c.arm, std::string(markName) == "expect2", why);
    if (st == Step::Invalid) { Decide(RV::Outcome::Invalid, "%s", why.c_str()); return; }
    if (st == Step::Wait) { Overdue(); return; }   // a watch the arm reads through is not live yet
    if (std::string(markName) == "expect") PS::Mark("armed", D::ArmedText(c.arm));
    UE_LOGI("%sthe client is armed (cue %u seen %u times, baseline %d)", kHead, D::CueOf(c.arm), D::g_s.c0, D::g_s.base);
    g_stage = 1;
    Enter("the cue's arrival");
}

void ClientTick(bool rejoined) {
    const Chosen c = Choose();
    std::string why;
    switch (g_stage) {
    case 0: Arming(rejoined ? "expect2" : "expect"); return;
    case 1:
        D::TickWatches(c.arm);
        if (D::IsClientOriginated(c.arm)) {   // the client's own act, which its lane is to tell the host
            std::string go;
            if (!PS::Peek("go", go)) { Overdue(); return; }   // the host's puppet of this client stands where it does
            const Step st = D::ClientOriginate(c.arm, why);
            if (st == Step::Wait) { Overdue(); return; }
            if (st == Step::Invalid) { Decide(RV::Outcome::Invalid, "%s", why.c_str()); return; }
            if (st == Step::Fail) { Decide(RV::Outcome::Fail, "%s", why.c_str()); return; }
            PS::Mark("got", why);
            UE_LOGI("%sthe client acted: %s", kHead, why.c_str());
            g_stage = 3;
            return;
        }
        if (D::IsRefusal(c.arm)) {   // the client's own call, which the lane is to stop
            bool refused = false;
            const Step st = D::ClientAct(c.arm, refused, why);
            if (st == Step::Wait) { Overdue(); return; }
            if (st == Step::Invalid) { Decide(RV::Outcome::Invalid, "%s", why.c_str()); return; }
            if (!refused) {
                Decide(RV::Outcome::Fail, "this client's own call of the %s arm ran its body: the lane did not refuse it", c.tag);
                return;
            }
            PS::Mark("got", "the client's own call was refused");
            UE_LOGI("%sthe client's own call was refused", kHead);
            g_stage = 3;
            return;
        }
        if (!D::Arrived(c.arm)) { Overdue(); return; }
        g_stage = 2;   // the lanes apply inside the cue's dispatch: the state is read on the next frame
        return;
    case 2:
        if (!D::Holds(c.arm, why)) {
            Decide(RV::Outcome::Fail, "cue %u arrived and its effect is not here: %s", D::CueOf(c.arm), why.c_str());
            return;
        }
        PS::Mark(rejoined ? "join_got" : "got", why);
        UE_LOGI("%sthe client shows the effect: %s", kHead, why.c_str());
        g_stage = 3;
        if (c.join) UE_LOGI("event-cue: JOIN LIFE%d DONE: %s", rejoined ? 2 : 1, why.c_str());
        return;
    default: return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    const Chosen c = Choose();
    if (c.arm == Arm::Off || g_ended || !session || !session->running() || !session->connected()) return;
    if (!Arrive(*session)) return;
    if (IsHost()) {
        HostTick();
        return;
    }
    static const bool s_rejoined = c.join && coop::config::ReadEnv("VOTVCOOP_EVENT_CUE_DRILL_REJOIN") == "1";
    ClientTick(s_rejoined);
}

}  // namespace coop::dev::event_cue_drill
