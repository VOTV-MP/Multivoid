// coop/dev/bury_drill_use.cpp -- see coop/dev/bury_drill_use.h.

#include "coop/dev/bury_drill_use.h"

#include "build_probe_detail.h"   // FaceTowards, ViewOn (src/coop/dev)
#include "drive_drill_verbs.h"    // Throw (src/coop/dev)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_use_client.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_use.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <vector>

namespace coop::dev::bury_drill_use {
namespace {

namespace RV  = coop::rig_verdict;
namespace H   = ue_wrap::dirthole_hole;
namespace DU  = ue_wrap::dirthole_use;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;

namespace DR  = coop::director;
namespace HC  = coop::hand_carry;
namespace BHC = coop::bury_hole_client;
namespace BUC = coop::bury_use_client;
namespace BD  = coop::dev::build_probe::detail;
namespace DV  = coop::dev::drive_drill_verbs;

constexpr const char* kTag = "bury-drill";
constexpr uint64_t kBoundMs = 300000;      // a bound only says INVALID
constexpr float kWalkReachCm = 70.f;       // the client stands this close to the hole it uses
constexpr int kWalkDeadlineS = 300;
constexpr float kRestCmPerS = 5.f;         // a thrown ball slower than this is at rest: its physics has settled
constexpr uint32_t kRestTicks = 30;        // consecutive pump ticks at rest (the settle of a body, not a wait on a verdict)
constexpr uint32_t kNoHoleId = 0x00FFFFFFu;  // a hole id the host never gave (ids count up from 1): the fill arm's barrier names it

enum class Step { WaitReady, WaitHole, Walk, Hand, Aim, Act, Wait, Done };

struct Hole {
    uint32_t id = 0;
    ue_wrap::CachedObjRef actor;
};

Mode g_mode = Mode::Fill;
Step g_step = Step::WaitReady;
bool g_hooked = false, g_handTaken = false, g_acted = false, g_goneSeen = false, g_consumed = false;
bool g_overlapSeen = false, g_askAnswered = false;   // fill_thrown: the thrown ball overlapped the hole here; the fill ask was refused
uint8_t g_askReason = 0;
uint64_t g_stepMs = 0;
uint32_t g_target = 0, g_fillsBefore = 0, g_restTicks = 0, g_barrierId = 0;
std::vector<Hole> g_holes;                 // the host's holes this client was told of
ue_wrap::CachedObjRef g_targetActor, g_ball;   // g_ball: the actor that left the hand at the throw
ue_wrap::FVector g_targetAt{};
std::shared_ptr<DR::BackgroundWalk> g_walk;
ue_wrap::save_record::SaveRecord g_record;   // fill: the held item's record, which the barrier ask carries

const char* ArmName() { return g_mode == Mode::Fill ? "fill" : g_mode == Mode::FillThrown ? "fill_thrown" : "bury"; }
const wchar_t* ItemRow() { return g_mode == Mode::Bury ? L"brick" : L"dirtball"; }
const wchar_t* ItemClass() { return g_mode == Mode::Bury ? L"prop_C" : L"prop_dirtball_C"; }

// The dev row of the fill_thrown arm's red: the client asks the host for no fill, resolved once.
bool FillAskOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_fill_ask_off);
    return s;
}

void CancelWalk() {
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

void Say(RV::Outcome o, const char* text) {
    CancelWalk();
    g_step = Step::Done;
    RV::Say(kTag, o, "%s: %s", ArmName(), text);
}

void Go(Step s) {
    g_step = s;
    g_stepMs = coop::net::NowMs();
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- the lane's events, told by the hooks ----

void OnBorn(uint32_t id, void* actor) {
    if (g_holes.size() >= 8) return;
    Hole h;
    h.id = id;
    h.actor.Set(actor);
    g_holes.push_back(h);
}

void OnGone(uint32_t id) {
    if (g_target == 0 || id != g_target || g_goneSeen) return;
    g_goneSeen = true;
}

const char* ReasonName(uint8_t reason) {
    switch (reason) {
    case coop::net::bury_reason::kFar:    return "far";
    case coop::net::bury_reason::kFast:   return "fast";
    case coop::net::bury_reason::kCap:    return "cap";
    case coop::net::bury_reason::kHand:   return "hand";
    case coop::net::bury_reason::kGround: return "ground";
    case coop::net::bury_reason::kDead:   return "dead";
    case coop::net::bury_reason::kFilter: return "filter";
    case coop::net::bury_reason::kErie:   return "erie";
    case coop::net::bury_reason::kPlant:  return "plant";
    case coop::net::bury_reason::kBusy:   return "busy";
    default:                              return "unknown";
    }
}

// fill: the host's Consumed comes on the ordered lane before the answer to the barrier ask, so by that answer the hand is what it will be.
void JudgeFill() {
    void* const held = HC::LocalHeld();
    const bool inHand = held && R::IsLive(held);
    if (g_consumed && !inHand) return Say(RV::Outcome::Pass, "the hole ended on both peers and the dirtball is gone from the client's hand (the host's Consumed)");
    if (inHand) return Say(RV::Outcome::Fail, "the hole ended and the dirtball is still in the client's hand when the host's next answer came: its Consumed did not destroy it");
    Say(RV::Outcome::Fail, "the hole ended and the hand is empty, but no Consumed came before the host's next answer");
}

void OnAnswer(uint32_t requestId, bool consumed, uint8_t reason) {
    if (g_step == Step::Done) return;
    if (consumed) {
        g_consumed = true;
        return;
    }
    if (g_barrierId != 0 && requestId == g_barrierId) {
        if (reason != coop::net::bury_reason::kDead) {
            char why[120];
            std::snprintf(why, sizeof(why), "the barrier ask of a hole the host never gave was refused as %s, not dead", ReasonName(reason));
            return Say(RV::Outcome::Invalid, why);
        }
        return JudgeFill();
    }
    if (g_mode == Mode::FillThrown) {   // the ask path has answered: the verdict is the hole's end, or the ball at rest beside a standing hole
        g_askAnswered = true;
        g_askReason = reason;
        return;
    }
    char why[160];
    std::snprintf(why, sizeof(why), "the host refused this client's use of the hole as %s: the arm's staging is not what the host takes", ReasonName(reason));
    Say(RV::Outcome::Invalid, why);
}

// fill_thrown: the thrown ball overlapped the hole copy here, the hit that happened (the client's own box PRE).
void OnOverlap(uint32_t holeId, void* ball) {
    if (g_mode != Mode::FillThrown || !g_acted || holeId != g_target || g_overlapSeen || !g_ball.Is(ball)) return;
    g_overlapSeen = true;
    UE_LOGI("bury-drill: fill_thrown: the thrown ball overlapped hole %u here", holeId);
}

void Hooked() {
    if (g_hooked) return;
    g_hooked = true;
    BHC::SetBornHook(&OnBorn);
    BHC::SubscribeGone(&OnGone);
    BUC::SetAnswerHook(&OnAnswer);
    BUC::SetOverlapHook(&OnOverlap);
}

// ---- the steps ----

void PickHole(void* me) {
    ue_wrap::FVector mine{};
    if (!E::TryGetActorLocation(me, mine)) return;
    float best = 0.f;
    const Hole* pick = nullptr;
    for (const Hole& h : g_holes) {
        ue_wrap::FVector at{};
        void* const actor = h.actor.Get();
        if (!actor || !E::TryGetActorLocation(actor, at)) continue;
        const float d = Dist(mine, at);
        if (!pick || d < best) {
            best = d;
            pick = &h;
            g_targetAt = at;
        }
    }
    if (!pick) return;
    g_target = pick->id;
    g_targetActor = pick->actor;
    g_walk = DR::StartBackgroundWalk(g_targetAt, kWalkReachCm, kWalkDeadlineS, false, g_targetActor.Get());   // walked up to, never deleted
    UE_LOGI("bury-drill: %s: walking to the host's hole %u at %.0f %.0f %.0f (%.0f cm away)", ArmName(), g_target, static_cast<double>(g_targetAt.X),
            static_cast<double>(g_targetAt.Y), static_cast<double>(g_targetAt.Z), static_cast<double>(best));
    Go(Step::Walk);
}

void Walk() {
    const int st = g_walk ? g_walk->state.load() : 2;
    if (st == 0) return;
    g_walk.reset();
    if (st == 1) return Go(Step::Hand);
    Say(RV::Outcome::Invalid, "the director's walk to the hole failed or ran out of its deadline");
}

void Hand() {
    if (!g_handTaken) {
        g_handTaken = true;
        if (!coop::dev::drill_hand::TakeIntoHandNow(ItemRow(), ItemClass())) Say(RV::Outcome::Invalid, "the item did not come into the hand");
        return;
    }
    void* const held = HC::LocalHeld();
    if (!coop::hand_item::OwnAnnounced(ItemClass()) || !held) return;   // the hold goes to the host ahead of the ask
    if (g_mode == Mode::Fill) {   // the barrier ask at the hole's end carries this item's record
        std::optional<HC::Capture> cap = HC::CaptureHeld(held);
        if (!cap) return Say(RV::Outcome::Invalid, "the held dirtball has no record the lane would send");
        g_record = cap->record;
    }
    Go(g_mode == Mode::FillThrown ? Step::Aim : Step::Act);
}

void Aim(void* me) {
    if (!g_targetActor.Alive()) return Say(RV::Outcome::Invalid, "the hole is gone before the throw");
    BD::FaceTowards(me, g_targetAt);
    if (!BD::ViewOn(g_targetAt)) return;
    g_ball.Set(HC::LocalHeld());   // the actor that leaves the hand at the throw is the thrown ball
    g_fillsBefore = BUC::FillsAsked();
    if (!DV::Throw(me)) return Say(RV::Outcome::Invalid, "throwHoldingProp did not run");
    UE_LOGI("bury-drill: fill_thrown: the client threw its dirtball at hole %u (the fill ask is %s)", g_target, FillAskOff() ? "off by the red" : "on");
    g_acted = true;
    Go(Step::Wait);
}

// The hole's own verb, as mainPlayer calls it on what it looks at: the local player, its held item.
void Act(void* me) {
    void* const hole = g_targetActor.Get();
    void* const held = HC::LocalHeld();
    if (!hole || !held) return Say(RV::Outcome::Invalid, "the hole or the held item is gone before the use");
    g_acted = true;
    if (!DU::PlayerUsedOn(hole, me, held)) return Say(RV::Outcome::Invalid, "the hole's playerUsedOn did not run");
    UE_LOGI("bury-drill: %s: the client used its item on the host's hole %u", ArmName(), g_target);
    Go(Step::Wait);
}

// fill: the hole's end is the cue, and the host's Consumed rides the ordered lane right behind it. An ask for a hole the host never gave is
// answered after that Consumed, so its answer (OnAnswer) is the point after which the hand cannot change: no tick count stands in for it.
void WaitFill() {
    if (!g_goneSeen || g_barrierId != 0) return;
    g_barrierId = BUC::SendUse(kNoHoleId, g_record);
    if (g_barrierId == 0) Say(RV::Outcome::Invalid, "the barrier ask was not sent");
}

// fill_thrown: the hole's end is the PASS (or INVALID under the red), the client's own overlap PRE on the hole copy is the hit that happened,
// and the thrown ball at rest after that hit beside a standing hole, with the ask path answered (refused, or never made), is the FAIL. No
// overlap ever is a throw that missed, never a FAIL.
void WaitThrown() {
    if (g_goneSeen) {
        const bool asked = BUC::FillsAsked() > g_fillsBefore;
        if (FillAskOff()) return Say(RV::Outcome::Invalid, "the hole ended with no fill asked: the host's own overlap filled it, so the red proves nothing");
        return Say(RV::Outcome::Pass, asked ? "the hole ended after the client's Fill ask was made (the host's own overlap may have raced it: its end-of-session "
                                              "line counts which ran)"
                                            : "the hole ended with no Fill ask made: the host's own overlap filled it (M5-new)");
    }
    void* const ball = g_ball.Get();
    if (!ball) return;   // the ball is gone: the hole's end follows it
    const ue_wrap::FVector v = E::GetActorVelocity(ball);
    const bool slow = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) < kRestCmPerS;
    g_restTicks = slow ? g_restTicks + 1 : 0;
    if (g_restTicks < kRestTicks) return;
    if (!g_overlapSeen) return Say(RV::Outcome::Invalid, "the thrown ball came to rest and never overlapped the hole copy here: the throw missed");
    const bool asked = BUC::FillsAsked() > g_fillsBefore;
    if (asked && !g_askAnswered) return;   // a granted ask answers by the hole's end: it is awaited
    char why[200];
    if (g_askAnswered)
        std::snprintf(why, sizeof(why), "the thrown ball overlapped the hole and rests, the hole stands: the host refused the Fill ask as %s and its own overlap did not fill it",
                      ReasonName(g_askReason));
    else
        std::snprintf(why, sizeof(why), "the thrown ball overlapped the hole and rests, the hole stands: no Fill ask was made and the host's own overlap did not fill it");
    Say(RV::Outcome::Fail, why);
}

}  // namespace

void TickClient(Mode mode, uint64_t now) {
    if (g_step == Step::Done) return;
    g_mode = mode;
    Hooked();
    void* const me = coop::players::Registry::Get().Local();
    if (g_step == Step::WaitReady) {
        if (!me || !BHC::DrainApplied() || !coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(Step::WaitHole);
    }
    if (now - g_stepMs > kBoundMs) return Say(RV::Outcome::Invalid, "a step did not end within its bound");
    if (!me) return;
    switch (g_step) {
    case Step::WaitHole: return PickHole(me);
    case Step::Walk: return Walk();
    case Step::Hand: return Hand();
    case Step::Aim: return Aim(me);
    case Step::Act: return Act(me);
    case Step::Wait:
        if (g_mode == Mode::Fill) return WaitFill();
        if (g_mode == Mode::FillThrown) return WaitThrown();
        return;   // bury: bury_drill's pulled continuation says the verdict at the mound's end
    default: return;
    }
}

bool StageHole(std::initializer_list<float> radiiCm) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    for (const float r : radiiCm)
        for (int i = 0; i < 24; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / 24.f;
            const H::GroundRead g = H::GroundAt({at.X + r * std::cos(a), at.Y + r * std::sin(a), at.Z});
            if (g.verdict != H::Ground::Takes || std::fabs(g.point.Z - at.Z) >= 200.f) continue;
            H::Hole h;
            h.at = g.point;
            h.matType = g.matType;
            if (!H::Spawn(h)) continue;
            UE_LOGI("bury-drill: the host dug a hole of its own at %.0f %.0f %.0f (%.0f cm from its player)", static_cast<double>(g.point.X),
                    static_cast<double>(g.point.Y), static_cast<double>(g.point.Z), static_cast<double>(r));
            return true;
        }
    return false;
}

void OnDisconnect() {
    CancelWalk();
    g_step = Step::WaitReady;
    g_hooked = g_handTaken = g_acted = g_goneSeen = g_consumed = g_overlapSeen = g_askAnswered = false;
    g_stepMs = 0;
    g_askReason = 0;
    g_target = g_fillsBefore = g_restTicks = g_barrierId = 0;
    g_holes.clear();
    g_targetActor.Reset();
    g_ball.Reset();
    g_record = ue_wrap::save_record::SaveRecord{};
}

}  // namespace coop::dev::bury_drill_use
