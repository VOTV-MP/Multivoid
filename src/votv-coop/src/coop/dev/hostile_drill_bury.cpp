// coop/dev/hostile_drill_bury.cpp -- see coop/dev/hostile_drill_bury.h.

#include "coop/dev/hostile_drill_bury.h"

#include "hostile_drill_bury_use.h"   // the use arm (src/coop/dev)

#include "coop/dev/bury_mound_walk.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/bury/bury_dig_client.h"
#include "coop/world/bury/bury_hole_client.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_hole.h"

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>

namespace coop::dev::hostile_drill::bury {
namespace {

namespace N = coop::net;
namespace H = ue_wrap::dirthole_hole;
namespace E = ue_wrap::engine;
namespace MW = coop::dev::bury_mound_walk;

constexpr float kFarCm = 8000.f;            // past the dig's reach by a long way
constexpr float kAirCm = 400.f;             // above the ground, inside the reach, outside the ground trace's 100 cm
constexpr float kSameHoleCm = 60.f;         // a hole born this close to an ask's place is that ask's
constexpr uint64_t kCapSpacingMs = 400;     // the least between two asks of the fill: past the judge's 300 ms, under its ask budget
constexpr uint32_t kCapAsks = 70;           // a bound on the fill, never reached by a judge that counts
constexpr uint64_t kBoundMs = 300000;       // a bound only says INCONCLUSIVE

enum class Step { WaitReady, Stand, NoHand, Far, Ground, Fast, Cap, Done };
Step g_step = Step::WaitReady;
MW::MoundWalk g_walk;             // the director's walk to a mound of the host's, whose ground the dig takes
bool g_hooked = false, g_asked = false;
uint64_t g_stepMs = 0, g_lastAskMs = 0;
ue_wrap::FVector g_good{};        // a place the dig takes, near the player
ue_wrap::FVector g_askAt{};       // where the newest ask asked
uint32_t g_expect = 0;            // the request whose answer ends the step
uint8_t g_expectReason = 0;
uint32_t g_grants = 0;            // holes born here beside the good place since the fast step
uint32_t g_capAsks = 0;           // the asks of the fill the judge answered other than "too fast"
uint32_t g_firstReq = 0;          // the fast step's first ask: a grant is silent, so any answer to it is a refusal
bool g_inFlight = false;          // the fill's newest ask has no outcome yet (a birth here or an answer)
bool g_fastHeld = false;          // the fast step's answer came before any hole row: judged at the row, or at the host's drain-done
uint32_t g_failedAtStep = 0;      // the hole copies this client could not make when the step began

// The family's verdict form (hostile_drill.cpp, Fail): the rig matches the exact string "<arm> FAIL:", so FAIL and INCONCLUSIVE are said
// at WARN with a colon, and only PASS with " -- " at INFO.
void Done(const char* marker, const char* why) {
    if (std::strcmp(marker, "PASS") == 0) UE_LOGI("[HOSTILE-DRILL] bury_dig PASS -- %s", why);
    else UE_LOGW("[HOSTILE-DRILL] bury_dig %s: %s", marker, why);
    g_walk.Reset();
    g_step = Step::Done;
}

// A step that expected `want` holes born here saw g_grants. A copy this client could not make leaves the count short, which is the
// receiving side's defect and no verdict on the judge: INCONCLUSIVE.
void WrongCount(const char* what, uint32_t want) {
    char why[200];
    const uint32_t failed = coop::bury_hole_client::FailedCopies() - g_failedAtStep;
    if (failed != 0) {
        std::snprintf(why, sizeof(why), "%s: %u hole(s) born here, not %u, and this client could not make %u copy(ies) of the host's rows", what,
                      g_grants, want, failed);
        return Done("INCONCLUSIVE", why);
    }
    std::snprintf(why, sizeof(why), "%s: the host granted %u hole(s), not %u", what, g_grants, want);
    Done("FAIL", why);
}

bool OwnJoinOver() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void Go(Step s) {
    g_step = s;
    g_stepMs = coop::net::NowMs();
    g_asked = false;
    g_inFlight = g_fastHeld = false;
    g_firstReq = 0;
    g_failedAtStep = coop::bury_hole_client::FailedCopies();
}

// A good place within the host's reach of the player (500 cm in total, bury_dig_host): the first of two rings of 200 and 400 cm, twelve
// bearings each, where the dig's own ground trace takes the ground within 200 cm of the player's height, so the place is under 450 cm away.
// The player stands up to a mound of the host's first (the Stand step): a mound is only ever spawned on ground the dig takes, and the
// client's spawn spot in a fresh game has none within the rings.
bool PickGood(const ue_wrap::FVector& me) {
    for (float r = 200.f; r <= 400.f; r += 200.f)
        for (int i = 0; i < 12; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / 12.f;
            const H::GroundRead g = H::GroundAt({me.X + r * std::cos(a), me.Y + r * std::sin(a), me.Z});
            if (g.verdict == H::Ground::Takes && std::fabs(g.point.Z - me.Z) < 200.f) {
                g_good = g.point;
                return true;
            }
        }
    return false;
}

// One forged ask, as the lane's own send makes it. The expected answer's request id is kept; 0 when the link refused it.
uint32_t Send(const ue_wrap::FVector& at) {
    N::BuryDigAskPayload p{};
    p.op = N::bury_ask_op::kDig;
    p.cls = 0;
    p.matType = 0;
    p.place[0] = at.X;
    p.place[1] = at.Y;
    p.place[2] = at.Z;
    g_askAt = at;
    g_lastAskMs = coop::net::NowMs();
    return coop::bury_dig_client::SendAsk(p);
}

// The fast step's count, when the second ask's refusal and every hole row ahead of it are in: exactly one hole was granted.
void JudgeFast() {
    g_fastHeld = false;
    if (g_grants != 1) return WrongCount("the fast ask was refused", 1);
    Go(Step::Cap);
}

// The host's hole drain for this client is over: a fast step that held its judgement for it reads the count now.
void OnDrainDone(uint32_t) {
    if (g_step == Step::Fast && g_fastHeld) JudgeFast();
}

// The host's answer to one of this client's asks: the step it ends is judged at once.
void OnAnswer(uint32_t requestId, uint8_t reason) {
    if (g_step == Step::Done) return;
    if (g_step == Step::Fast && g_firstReq != 0 && requestId == g_firstReq) {
        char why[200];
        std::snprintf(why, sizeof(why), "the host refused the fast step's first ask, at a place the dig takes, for reason %u: the step cannot show "
                      "the second ask's refusal", static_cast<unsigned>(reason));
        Done("INCONCLUSIVE", why);
        return;
    }
    if (requestId != g_expect) return;
    if (g_step == Step::Cap && reason == N::bury_reason::kFast) {   // the judge's pace was not yet over at the host: the same ask is made again
        g_inFlight = false;
        --g_capAsks;
        return;
    }
    if (reason != g_expectReason) {
        char why[160];
        std::snprintf(why, sizeof(why), "the host refused request %u for reason %u, the step needs %u", requestId,
                      static_cast<unsigned>(reason), static_cast<unsigned>(g_expectReason));
        Done("FAIL", why);
        return;
    }
    switch (g_step) {
    case Step::NoHand: Go(Step::Far); return;
    case Step::Far: Go(Step::Ground); return;
    case Step::Ground: Go(Step::Fast); return;
    case Step::Fast:
        // The first ask's hole row rides the same ordered lane as the answer, ahead of it, unless the host's drain of this slot is still
        // running: then the row is queued behind the drain and the answer comes first. The judgement waits for the row, or for the
        // drain's end, which every row ahead of it precedes.
        if (g_grants == 0 && !coop::bury_hole_client::DrainApplied()) {
            g_fastHeld = true;
            return;
        }
        return JudgeFast();
    case Step::Cap: {
        if (g_grants != 64) return WrongCount("the cap refused the ask", 64);
        Done("PASS", "no hand, a far place, bad ground, a second dig at once and a 65th hole were each refused for their own reason");
        return;
    }
    default: return;
    }
}

// A hole of the host's born here: when it stands at the newest ask's place, the host granted that ask.
void OnBorn(uint32_t id, void* actor) {
    H::Hole h;
    if (g_step == Step::Done || g_step == Step::WaitReady || !H::Read(actor, h) || Dist(h.at, g_askAt) > kSameHoleCm) return;
    if (g_step == Step::NoHand || g_step == Step::Far || g_step == Step::Ground) {
        char why[140];
        std::snprintf(why, sizeof(why), "the host made hole %u for an ask that must be refused (step %d)", id, static_cast<int>(g_step));
        Done("FAIL", why);
        return;
    }
    ++g_grants;
    if (g_step == Step::Fast && g_fastHeld) return JudgeFast();   // the row the answer came ahead of
    if (g_step == Step::Cap) {
        g_inFlight = false;   // the ask the fill had in flight was granted
        if (g_grants > 64) Done("FAIL", "the host granted a 65th hole: its count of living holes is not bounded");
    }
}

}  // namespace

Arm ArmOf(const std::string& value) { return value == "bury_dig" ? Arm::BuryDig : value == "bury_use" ? Arm::BuryUse : Arm::None; }

const char* ArmName(Arm a) { return a == Arm::BuryDig ? "bury_dig" : a == Arm::BuryUse ? "bury_use" : "off"; }

void TickHost(coop::net::Session& s, Arm a) {
    if (a == Arm::BuryUse) coop::dev::hostile_drill::bury_use::TickHost(s);
}

void TickClient(coop::net::Session* s, Arm a) {
    if (a == Arm::BuryUse) return coop::dev::hostile_drill::bury_use::TickClient(s);
    if (g_step == Step::Done) return;
    if (!g_hooked) {
        g_hooked = true;
        coop::bury_dig_client::SetAnswerHook(&OnAnswer);
        coop::bury_hole_client::SetBornHook(&OnBorn);
        coop::bury_hole_client::SetDrainDoneHook(&OnDrainDone);
    }
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    const uint64_t now = coop::net::NowMs();
    if (g_step == Step::WaitReady) {
        if (!me || !OwnJoinOver()) return;
        switch (g_walk.Begin(me, nullptr, "hostile bury_dig")) {
        case MW::Start::Walking: return Go(Step::Stand);
        case MW::Start::Unread: return Done("INCONCLUSIVE", "the client's mound list does not read, so no stand on ground the dig takes");
        case MW::Start::NoMound: return Done("INCONCLUSIVE", "the client holds no mound of the host's to stand beside");
        }
        return;
    }
    // A copy of the host's row this client could not make is known at once: a count short by it is the receiving side's defect and no verdict
    // on the judge, so no step waits to the bound for an answer that cannot change that.
    if (coop::bury_hole_client::FailedCopies() != g_failedAtStep)
        return Done("INCONCLUSIVE", "this client could not make a copy of one of the host's hole rows, so no count of this step can be trusted");
    if (now - g_stepMs > kBoundMs) return Done("INCONCLUSIVE", "a step ended on no answer and no hole within its bound");
    if (!me || !E::TryGetActorLocation(me, at)) return;
    switch (g_step) {
    case Step::Stand:
        switch (g_walk.Tick()) {
        case MW::State::Walking: return;
        case MW::State::Moved: return Go(Step::Stand);
        case MW::State::Exhausted: return Done("INCONCLUSIVE", "the director's walk to each mound it tried failed or ran out of its deadline");
        case MW::State::Arrived: break;
        }
        if (!PickGood(at)) return Done("INCONCLUSIVE", "no ground the dig takes within the host's reach of the client, beside a mound");
        UE_LOGI("[HOSTILE-DRILL] bury_dig the good place is %.0f %.0f %.0f", static_cast<double>(g_good.X), static_cast<double>(g_good.Y),
                static_cast<double>(g_good.Z));
        return Go(Step::NoHand);
    case Step::NoHand:
        if (g_asked) return;
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr)) return Done("INCONCLUSIVE", "the hand was not emptied");
        g_asked = true;
        g_expectReason = N::bury_reason::kHand;
        g_expect = Send(g_good);
        if (!g_expect) Done("INCONCLUSIVE", "the ask was not sent");
        return;
    case Step::Far:
        if (g_asked) return;
        if (!coop::hand_item::OwnAnnounced(L"prop_shovel_C")) {   // the shovel's hold goes to the host ahead of the ask
            if (!coop::hand_item::LocalHandActor() && !coop::dev::drill_hand::TakeIntoHandNow(L"shovel", L"prop_shovel_C"))
                Done("INCONCLUSIVE", "a shovel did not come into the hand");
            return;
        }
        g_asked = true;
        g_expectReason = N::bury_reason::kFar;
        g_expect = Send({g_good.X + kFarCm, g_good.Y, g_good.Z});
        if (!g_expect) Done("INCONCLUSIVE", "the ask was not sent");
        return;
    case Step::Ground:
        if (g_asked) return;
        g_asked = true;
        g_expectReason = N::bury_reason::kGround;
        g_expect = Send({at.X, at.Y, at.Z + kAirCm});
        if (!g_expect) Done("INCONCLUSIVE", "the ask was not sent");
        return;
    case Step::Fast: {
        if (g_asked) return;
        g_asked = true;
        g_grants = 0;
        g_firstReq = Send(g_good);
        if (!g_firstReq) return Done("INCONCLUSIVE", "the first ask was not sent");
        g_expectReason = N::bury_reason::kFast;
        g_expect = Send(g_good);   // in the same tick, behind the first on the one ordered lane
        if (!g_expect) Done("INCONCLUSIVE", "the second ask was not sent");
        return;
    }
    case Step::Cap:
        // One ask at a time: the next goes when the last one's outcome is known (its hole born here, or an answer), and not sooner than
        // the spacing, so the host's own clock of the judge's pace and its ask budget decide nothing here.
        if (g_inFlight || now - g_lastAskMs < kCapSpacingMs || g_capAsks >= kCapAsks) return;
        ++g_capAsks;
        g_inFlight = true;
        g_expectReason = N::bury_reason::kCap;
        g_expect = Send(g_good);
        if (!g_expect) Done("INCONCLUSIVE", "an ask of the fill was not sent");
        return;
    default:
        return;
    }
}

void OnDisconnect() {
    coop::dev::hostile_drill::bury_use::OnDisconnect();
    g_walk.Reset();
    g_step = Step::WaitReady;
    g_hooked = g_asked = false;
    g_stepMs = g_lastAskMs = 0;
    g_expect = 0;
    g_grants = g_capAsks = 0;
    g_firstReq = g_failedAtStep = 0;
    g_inFlight = g_fastHeld = false;
}

}  // namespace coop::dev::hostile_drill::bury
