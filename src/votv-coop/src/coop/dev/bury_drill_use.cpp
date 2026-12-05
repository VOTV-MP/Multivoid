// coop/dev/bury_drill_use.cpp -- see coop/dev/bury_drill_use.h.

#include "coop/dev/bury_drill_use.h"

#include "build_probe_detail.h"   // FaceTowards, ViewOn (src/coop/dev)
#include "drive_drill_verbs.h"    // Throw (src/coop/dev)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_use_client.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_use.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace coop::dev::bury_drill_use {
namespace {

namespace RV  = coop::rig_verdict;
namespace H   = ue_wrap::dirthole_hole;
namespace DU  = ue_wrap::dirthole_use;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace OI  = ue_wrap::object_index;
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
constexpr uint32_t kSettleTicks = 3;       // the pump ticks after a hole's end: the batch it arrived in has applied, Consumed with it
constexpr float kRestCmPerS = 5.f;         // a thrown ball slower than this is at rest
constexpr uint32_t kRestTicks = 30;        // consecutive pump ticks at rest, near a hole that stands: the throw missed
constexpr float kNearHoleCm = 250.f;       // a ball at rest this close to the hole is the throw's

enum class Step { WaitReady, WaitHole, Walk, Hand, Aim, Act, Wait, Done };

struct Hole {
    uint32_t id = 0;
    ue_wrap::CachedObjRef actor;
};

Mode g_mode = Mode::Fill;
Step g_step = Step::WaitReady;
bool g_hooked = false, g_handTaken = false, g_acted = false, g_goneSeen = false, g_consumed = false;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0, g_goneTick = 0, g_target = 0, g_fillsBefore = 0, g_restTicks = 0;
std::vector<Hole> g_holes;                 // the host's holes this client was told of
ue_wrap::CachedObjRef g_targetActor, g_ball;
ue_wrap::FVector g_targetAt{};
std::shared_ptr<DR::BackgroundWalk> g_walk;
std::vector<void*> g_ballsBefore;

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
    g_goneTick = g_ticks;
}

void OnAnswer(uint32_t, bool consumed, uint8_t reason) {
    if (g_step == Step::Done) return;
    if (consumed) {
        g_consumed = true;
        return;
    }
    char why[120];
    std::snprintf(why, sizeof(why), "the host refused this client's use or fill of the hole, reason %u: the arm's staging is not what the host takes",
                  static_cast<unsigned>(reason));
    Say(RV::Outcome::Invalid, why);
}

void Hooked() {
    if (g_hooked) return;
    g_hooked = true;
    BHC::SetBornHook(&OnBorn);
    BHC::SubscribeGone(&OnGone);
    BUC::SetAnswerHook(&OnAnswer);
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
    if (!coop::hand_item::OwnAnnounced(ItemClass()) || !HC::LocalHeld()) return;   // the hold goes to the host ahead of the ask
    Go(g_mode == Mode::FillThrown ? Step::Aim : Step::Act);
}

// The client's balls of the one class, the thrown one found among them once it stands.
void CollectBalls(std::vector<void*>& out) {
    void* const cls = OI::ClassByName(L"prop_dirtball_C");
    if (!cls) return;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        if (!R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
}

void Aim(void* me) {
    if (!g_targetActor.Alive()) return Say(RV::Outcome::Invalid, "the hole is gone before the throw");
    BD::FaceTowards(me, g_targetAt);
    if (!BD::ViewOn(g_targetAt)) return;
    g_ballsBefore.clear();
    CollectBalls(g_ballsBefore);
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

// fill: at the hole's end and the batch it arrived in applied, the item is gone from the hand (Consumed) or it is not.
void WaitFill() {
    if (!g_goneSeen || g_ticks - g_goneTick < kSettleTicks) return;
    void* const held = HC::LocalHeld();
    const bool inHand = held && R::IsLive(held);
    if (g_consumed && !inHand) return Say(RV::Outcome::Pass, "the hole ended on both peers and the dirtball is gone from the client's hand (the host's Consumed)");
    if (inHand) return Say(RV::Outcome::Fail, "the hole ended and the dirtball is still in the client's hand: the host's Consumed did not destroy it");
    Say(RV::Outcome::Fail, "the hole ended and the hand is empty, but no Consumed came");
}

// fill_thrown: the hole's end is the verdict (PASS, or INVALID under the red), and the thrown ball at rest beside a standing hole is the FAIL.
void WaitThrown() {
    if (g_goneSeen) {
        const bool asked = BUC::FillsAsked() > g_fillsBefore;
        if (FillAskOff()) return Say(RV::Outcome::Invalid, "the hole ended with no fill asked: the host's own overlap filled it, so the red proves nothing");
        return Say(RV::Outcome::Pass, asked ? "the hole ended by the client's Fill ask (the thrown ball is a host prop)"
                                            : "the hole ended with no Fill ask: the host's own overlap filled it (M5-new)");
    }
    void* ball = g_ball.Get();
    if (!ball) {
        std::vector<void*> now;
        CollectBalls(now);
        for (void* b : now) {
            bool before = false;
            for (void* old : g_ballsBefore) before = before || old == b;
            if (!before) {
                g_ball.Set(b);
                ball = b;
                break;
            }
        }
        if (!ball) return;
    }
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(ball, at)) return;
    const ue_wrap::FVector v = E::GetActorVelocity(ball);
    const bool slow = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) < kRestCmPerS;
    g_restTicks = slow ? g_restTicks + 1 : 0;
    if (g_restTicks >= kRestTicks && Dist(at, g_targetAt) < kNearHoleCm)
        Say(RV::Outcome::Fail, "the thrown ball is at rest at the hole and the hole stands: neither the host's overlap nor a Fill ask ended it");
    else if (g_restTicks >= kRestTicks)
        Say(RV::Outcome::Invalid, "the thrown ball came to rest away from the hole: the throw missed");
}

}  // namespace

void TickClient(Mode mode, uint64_t now) {
    if (g_step == Step::Done) return;
    g_mode = mode;
    ++g_ticks;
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
    g_hooked = g_handTaken = g_acted = g_goneSeen = g_consumed = false;
    g_stepMs = 0;
    g_ticks = g_goneTick = g_target = g_fillsBefore = g_restTicks = 0;
    g_holes.clear();
    g_targetActor.Reset();
    g_ball.Reset();
    g_ballsBefore.clear();
}

}  // namespace coop::dev::bury_drill_use
