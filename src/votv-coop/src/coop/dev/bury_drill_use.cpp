// coop/dev/bury_drill_use.cpp -- see coop/dev/bury_drill_use.h.

#include "coop/dev/bury_drill_use.h"

#include "build_probe_detail.h"   // FaceTowards, ViewOn (src/coop/dev)
#include "bury_drill_use_detail.h"   // the marks and Dist both halves use (src/coop/dev)
#include "drive_drill_verbs.h"    // Hold (src/coop/dev)

#include "coop/dev/bury_drill_dig.h"   // SwingShovel
#include "coop/dev/bury_drill_throw.h"
#include "coop/dev/bury_mound_walk.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/trash_channel.h"   // ClientCarryEid: the grab is confirmed by the carry toggle
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_dig_client.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_use_client.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_use.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::bury_drill_use {
namespace {

namespace RV  = coop::rig_verdict;
namespace PS  = harness::autotest::peer_signal;
namespace H   = ue_wrap::dirthole_hole;
namespace DU  = ue_wrap::dirthole_use;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;

namespace MW  = coop::dev::bury_mound_walk;
namespace HC  = coop::hand_carry;
namespace BHC = coop::bury_hole_client;
namespace BUC = coop::bury_use_client;
namespace BD  = coop::dev::build_probe::detail;
namespace DV  = coop::dev::drive_drill_verbs;
namespace DR  = coop::director;
namespace BDT = coop::dev::bury_drill_throw;

using detail::Dist;
using detail::kItemMark;
using detail::kStandMark;

constexpr const char* kTag = "bury-drill";

// The pile_fill arm's presses, the game's own input events: the use press grabs the pile the player looks at (the client's intercept sends the grab
// to the host), and the fire press throws the clump carried, along the camera (the intercept sends the hard throw).
DR::InputStub g_usePress{L"InpActEvt_use_K2Node_InputActionEvent_41"};
DR::InputStub g_firePress{L"InpActEvt_fire_K2Node_InputActionEvent_58"};
using detail::kPileRefusedMark;
constexpr uint64_t kBoundMs = 300000;      // a bound only says INVALID
constexpr float kBesideCm = 300.f;         // a hole born this close to the client's mound is the host's, dug for it (the rings reach 250 cm)
constexpr uint32_t kRestTicks = 30;        // consecutive pump ticks at rest (the settle of a body, not a wait on a verdict)

constexpr float kItemStillCm = 1.f;                // the mirror moved less than this between two ticks: its fall has settled
constexpr float kItemReachCm = 70.f;               // the director stops this far from the item: a hand's reach
constexpr float kBackReachCm = 50.f;               // and this far from the stand: the host's reach to the hole is 300 cm and its puppet trails the body
constexpr int kItemWalkDeadlineS = 120;            // a walk of a few metres; a bound only says INVALID
// Where the dig swing's dirt lands in the thrower's frame at the throw: behind and to the LEFT of its facing, not ahead (measured, bz15: five
// throws at five yaws landed 2 to 24 cm behind and 111 to 122 cm left; the game's NewVel takes five times the shovel's offset from the body).
// At shovel_fill's own aim (its dig 40 cm ahead, a steeper view than throw_measure's) the throw is steady (bz16, bz18): the ball is born 17 cm
// forward, 35 cm left and 18 cm up of the thrower, with a NewVel of 31 cm/s back, 99 left and 175 up. Where it lands then depends on how far it
// falls, so the landing is the fall to the hole's height under the engine's 980 cm/s2: fitted on those two runs, it gives bz18's (-1, -94)
// as (-2, -95) and bz16's (-2, -99) as (-4, -103). throw_measure's softer view throws farther (111 to 122 cm), so its numbers are not this arm's.
constexpr float kBornForwardCm = 17.f, kBornRightCm = -35.f, kBornUpCm = 18.f;
constexpr float kVelForward = -31.f, kVelRight = -99.f, kVelUp = 175.f;
constexpr float kGravity = 980.f;

// The landing in the thrower's frame (forward, right) for a landing `up` cm above the thrower's place (negative: below it). False when
// that height is above the throw's apex: the dirt never comes down there.
bool Landing(float up, float& forward, float& right) {
    const float drop = kBornUpCm - up;
    const float disc = kVelUp * kVelUp + 2.f * kGravity * drop;
    if (disc < 0.f) return false;
    const float t = (kVelUp + std::sqrt(disc)) / kGravity;
    forward = kBornForwardCm + kVelForward * t;
    right = kBornRightCm + kVelRight * t;
    return true;
}
constexpr float kStandReachCm = 15.f;              // the walk to the shovel_fill stand ends this near it: the landing is as far off as the stand is
                                                   // (bz16: 30 cm left the stand 130 cm out for a 118 cm landing, a miss; bz17: 10 cm ground 13 cm
                                                   // short of its goal to the walk's deadline; the fill box's half-extent is 15 cm)
constexpr float kRingSlackCm = 6.f;                // a stand this near the landing's ring swings from where it is
constexpr float kRingReachCm = 5.f;                // the step onto the ring ends this near it, or at its own short deadline
constexpr int kRingWalkDeadlineS = 20;
constexpr float kDigAheadCm[] = {40.f, 50.f, 60.f, 70.f};   // where the swing's dig trace is aimed, ahead of the stand: nearest first, so it is short of the hole
constexpr float kBarrierFarCm = 20000.f;           // the barrier's Dig ask names a place this far off: past any reach, so the host refuses it

enum class Step { WaitReady, Pick, Walk, WaitHole, Item, Fetch, HoldWait, Hand, Return, Aim, Act, Wait, Done };

const char* StepName(Step s) {
    switch (s) {
    case Step::WaitReady: return "WaitReady";
    case Step::Pick:      return "Pick";
    case Step::Walk:      return "Walk";
    case Step::WaitHole:  return "WaitHole";
    case Step::Item:      return "Item";
    case Step::Fetch:     return "Fetch";
    case Step::HoldWait:  return "HoldWait";
    case Step::Hand:      return "Hand";
    case Step::Return:    return "Return";
    case Step::Aim:       return "Aim";
    case Step::Act:       return "Act";
    case Step::Wait:      return "Wait";
    case Step::Done:      return "Done";
    }
    return "?";
}

Mode g_mode = Mode::Bury;
Step g_step = Step::WaitReady;
bool g_hooked = false, g_acted = false, g_goneSeen = false, g_stood = false, g_handTaken = false;
uint64_t g_stepMs = 0;
uint32_t g_target = 0, g_restTicks = 0, g_itemEid = 0, g_barrierId = 0;
uint32_t g_ownIds[8] = {};                 // the request ids of the asks this arm caused (the lane's use asks); an answer to any other is not the arm's
size_t g_ownCount = 0;
ue_wrap::FVector g_itemLast{};             // the client's mirror of the host's item, as it stood at the last tick
ue_wrap::FVector g_stand{};                // where the client stood beside the mound: the walk back ends there
std::shared_ptr<DR::BackgroundWalk> g_walk;   // the director's walk to the item, or back to the stand
ue_wrap::CachedObjRef g_targetActor;
ue_wrap::FVector g_targetAt{};
ue_wrap::FVector g_digPoint{};             // shovel_fill: the ground the swing's dig is aimed at
float g_landF = 0.f, g_landR = 0.f;       // shovel_fill: the landing the facing was chosen for, in the thrower's frame
bool g_ringStepped = false;               // shovel_fill: the step onto the landing's ring was taken
bool g_digPointSet = false;
MW::MoundWalk g_mounds;                   // the director's walk up to a mound, whose ground the dig takes

const char* ArmName() { return g_mode == Mode::PileFill ? "pile_fill" : g_mode == Mode::ShovelFill ? "shovel_fill" : "bury"; }

uint64_t InStepMs() {
    const uint64_t now = coop::net::NowMs();
    return g_stepMs != 0 && now >= g_stepMs ? now - g_stepMs : 0;
}

// Ends the director's walk in flight, if any: the verdict, or the session's end, leaves no walker running.
void CancelWalk() {
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

void Say(RV::Outcome o, const char* text) {
    UE_LOGI("bury-drill: %s: step %s ended after %llu ms: the verdict", ArmName(), StepName(g_step), static_cast<unsigned long long>(InStepMs()));
    g_mounds.Reset();
    CancelWalk();
    g_step = Step::Done;
    RV::Say(kTag, o, "%s: %s", ArmName(), text);
}

// Every step change says the step it leaves and how long it took, so a step that stalls is read from the log.
void Go(Step s) {
    UE_LOGI("bury-drill: %s: step %s ended after %llu ms, now %s", ArmName(), StepName(g_step), static_cast<unsigned long long>(InStepMs()),
            StepName(s));
    g_step = s;
    g_stepMs = coop::net::NowMs();
}

bool IsOwnAsk(uint32_t requestId) {
    for (size_t i = 0; i < g_ownCount; ++i)
        if (g_ownIds[i] == requestId) return true;
    return false;
}

void AddOwnAsk(uint32_t requestId) {
    if (g_ownCount < sizeof(g_ownIds) / sizeof(g_ownIds[0])) g_ownIds[g_ownCount++] = requestId;
    else UE_LOGW("bury-drill: %s: the arm's own request ids are full: request %u is not told apart", ArmName(), requestId);
}

// ---- the lane's events, told by the hooks ----

// The host's hole that stands beside the mound this client stood at, once it has stood there: the hole the host dug for the arm.
void OnBorn(uint32_t id, void* actor) {
    H::Hole h;
    if (!g_stood || !H::Read(actor, h)) return;
    if (g_target != 0) {   // the shovel_fill swing digs a hole of its own at its trace: the game's, said and not judged
        if (g_mode == Mode::ShovelFill && g_acted && id != g_target)
            UE_LOGI("bury-drill: shovel_fill: the swing's own dig made hole %u, %.0f cm from the target hole", id, static_cast<double>(Dist(h.at, g_targetAt)));
        return;
    }
    if (Dist(h.at, g_mounds.At()) > kBesideCm) return;
    g_target = id;
    g_targetActor.Set(actor);
    g_targetAt = h.at;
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
    case coop::net::bury_reason::kCannot: return "cannot";
    default:                              return "unknown";
    }
}

// The host's answer to one of this client's asks: a refusal of the arm's own use ends it INVALID, and its Consumed is not the verdict (the bury
// arm's is bury_drill's pulled continuation, at the mound's end).
void OnAnswer(uint32_t requestId, bool consumed, uint8_t reason) {
    if (g_step == Step::Done) return;
    if (!IsOwnAsk(requestId)) {   // an ask the arm did not cause is not the arm's to judge
        UE_LOGI("bury-drill: %s: the host's answer to request %u is not one of this arm's own asks: ignored", ArmName(), requestId);
        return;
    }
    if (consumed) return;
    char why[160];
    std::snprintf(why, sizeof(why), "the host refused this client's use of the hole as %s: the arm's staging is not what the host takes", ReasonName(reason));
    Say(RV::Outcome::Invalid, why);
}

// shovel_fill: the host's answers to a Dig ask that no other lane of the client owns. Before the barrier is sent, that is the swing's own dig
// (the game's dig notify asks the host for the hole it made): a refusal of it is known now, and the swing's dirt is not one the host will
// take. The barrier's own answer: the host refuses it (a far place) after judging the throw ask that went before it on the ordered lane, so a
// grant has been made by now. No born mark and the hole standing: the throw made no ball, the red's FAIL.
void OnBarrierAnswer(uint32_t requestId, uint8_t reason) {
    uint8_t refusedReason = 0;
    if (g_step == Step::Done) return;
    if (g_barrierId == 0 && g_acted) {
        char why[160];
        std::snprintf(why, sizeof(why), "the host refused the swing's own dig (request %u) as %s, so its dirt is not one the host takes", requestId,
                      ReasonName(reason));
        return Say(RV::Outcome::Invalid, why);
    }
    if (g_barrierId == 0 || requestId != g_barrierId || BDT::ThrowRefused(refusedReason)) return;
    const bool born = BDT::BallBorn();
    UE_LOGI("bury-drill: shovel_fill: the barrier's Dig ask was refused as %s: the host's ball %s, the hole %s", ReasonName(reason),
            born ? "was born" : "was not born", g_goneSeen ? "has ended" : "stands");
    if (!born && !g_goneSeen) Say(RV::Outcome::Fail, "no host ball was born for the throw by the answer to the barrier ask, and the hole stands");
}

// The lane sent an ask: the arm's own when its Act step is the cause, which is after g_acted is set and on its hole.
void OnAsk(uint32_t requestId, uint32_t holeId) {
    if (!g_acted || holeId != g_target) return;
    AddOwnAsk(requestId);
}

void Hooked() {
    if (g_hooked) return;
    g_hooked = true;
    BUC::SetAskHook(&OnAsk);
    BHC::SetBornHook(&OnBorn);
    if (!BHC::SubscribeGone(&OnGone)) Say(RV::Outcome::Invalid, "the hole lane's end subscribers are full: the hole's end cannot be told");
    BUC::SetAnswerHook(&OnAnswer);
    if (g_mode == Mode::ShovelFill) coop::bury_dig_client::SetAnswerHook(&OnBarrierAnswer);
}

// ---- the steps ----

void Pick(void* me) {
    switch (g_mounds.Begin(me, nullptr, ArmName())) {
    case MW::Start::Walking: return Go(Step::Walk);
    case MW::Start::Unread: return Say(RV::Outcome::Invalid, "the client's mound list does not read");
    case MW::Start::NoMound: return Say(RV::Outcome::Invalid, "the client holds no mound to stand beside");
    }
}

// The walk ended at a mound: the client says where it stands, and the host digs its hole beside that mound within the client's reach.
void Walk(void* me) {
    switch (g_mounds.Tick()) {
    case MW::State::Walking: return;
    case MW::State::Moved: return Go(Step::Walk);
    case MW::State::Exhausted: return Say(RV::Outcome::Invalid, "the director's walk to each mound it tried failed or ran out of its deadline");
    case MW::State::Arrived: break;
    }
    Stand st;
    st.mound = g_mounds.At();
    if (!E::TryGetActorLocation(me, st.player)) return Say(RV::Outcome::Invalid, "the client's own place does not read at the mound");
    g_stand = st.player;
    MarkStand(st);
    g_stood = true;
    UE_LOGI("bury-drill: %s: the client stands beside mound id %u; the host is told to dig beside it", ArmName(), g_mounds.Id());
    Go(Step::WaitHole);
}

void WaitHole() {
    if (g_target == 0) return;
    UE_LOGI("bury-drill: %s: the host's hole %u stands %.0f cm from the mound", ArmName(), g_target,
            static_cast<double>(Dist(g_targetAt, g_mounds.At())));
    Go(g_mode == Mode::ShovelFill ? Step::Hand : Step::Item);   // the shovel_fill arm takes no item: it takes a shovel
}

// The director's walks of this half: to the item, and back to the stand. State 0 walks, 1 arrived, 2 failed or ran out of its deadline.
enum class Walked { Walking, Arrived, Failed };

// `carry` keeps what the hand holds: the way back runs with the item in the hand, which the walk-to set's ClearHand would drop.
void StartWalk(const ue_wrap::FVector& to, float reachCm, bool carry, void* through, int deadlineS = kItemWalkDeadlineS) {
    CancelWalk();
    g_walk = DR::StartBackgroundWalk(to, reachCm, deadlineS, carry, through);
}

Walked PollWalk() {
    const int st = g_walk ? g_walk->state.load() : 2;
    if (st == 0) return Walked::Walking;
    g_walk.reset();
    return st == 1 ? Walked::Arrived : Walked::Failed;
}

// The item is a host prop the client takes the way a player gets one: the host spawns it clear of every hole and marks its element id; the
// client waits for its mirror to settle, and walks to it with the director.
void WaitItem(void* me) {
    if (g_itemEid == 0) {
        std::string text;
        if (!PS::Peek(kItemMark, text)) return;
        char* end = nullptr;
        const unsigned long eid = std::strtoul(text.c_str(), &end, 10);
        if (end == text.c_str() || eid == 0 || eid == coop::element::kInvalidId) return Say(RV::Outcome::Invalid, "the host's item mark does not read");
        g_itemEid = static_cast<uint32_t>(eid);
        g_itemLast = ue_wrap::FVector{};
        g_restTicks = 0;
    }
    void* const item = coop::element::LivePropActor(g_itemEid);
    ue_wrap::FVector at{};
    if (!item || !E::TryGetActorLocation(item, at)) return;   // its mirror is not here yet
    const bool still = Dist(at, g_itemLast) < kItemStillCm && !coop::prop_drive_stream::IsParked(item);
    g_itemLast = at;
    g_restTicks = still ? g_restTicks + 1 : 0;
    if (g_restTicks < kRestTicks) return;
    g_restTicks = 0;
    ue_wrap::FVector mine{};
    const double away = E::TryGetActorLocation(me, mine) ? static_cast<double>(Dist(mine, at)) : -1.0;
    StartWalk(at, kItemReachCm, false, item);   // walked up to, never deleted
    UE_LOGI("bury-drill: %s: the client walks to the host's item (prop %u) at %.0f %.0f %.0f, %.0f cm away", ArmName(), g_itemEid,
            static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), away);
    Go(Step::Fetch);
}

// The walk reached the item: the game's own hold takes it (mainPlayer's Hold Object, which a mirror asks of the host).
void Fetch(void* me) {
    switch (PollWalk()) {
    case Walked::Walking: return;
    case Walked::Failed: return Say(RV::Outcome::Invalid, "the director's walk to the host's item failed or ran out of its deadline");
    case Walked::Arrived: break;
    }
    void* const item = coop::element::LivePropActor(g_itemEid);
    if (!item) return Say(RV::Outcome::Invalid, "the host's item is gone from the client before its pickup");
    if (g_mode == Mode::PileFill) {   // a pile is grabbed by the use key: the looked-at actor is the pile, and the client's intercept asks the host
        E::WriteMainPlayerLookAtActor(me, item);
        if (!DR::PressInputEvent(me, g_usePress)) return Say(RV::Outcome::Invalid, "the use press through the input stub did not run");
        UE_LOGI("bury-drill: pile_fill: the client pressed use on the host's pile (prop %u)", g_itemEid);
        return Go(Step::HoldWait);
    }
    // A mirror's hold is asked of the host and ends a round trip after the call: the call itself answers false with the act pending.
    if (!DV::Hold(me, item) && coop::prop_act_request::dev::PendingId() == 0)
        return Say(RV::Outcome::Invalid, "the game's own pickup did not take the host's item");
    UE_LOGI("bury-drill: %s: the client took the host's item (prop %u) with the game's own hold", ArmName(), g_itemEid);
    Go(Step::HoldWait);
}

void HoldWait() {
    if (g_mode == Mode::PileFill) {   // the host's grant is the carry toggle the client's intercept keeps (a refusal leaves it unset: the bound says INVALID)
        const coop::element::ElementId carry = coop::trash_channel::ClientCarryEid();
        if (carry == coop::element::kInvalidId) return;
        UE_LOGI("bury-drill: pile_fill: the host granted the grab: the client carries prop %u", static_cast<uint32_t>(carry));
        return Go(Step::Hand);
    }
    if (coop::prop_act_request::dev::PendingId() != 0) return;
    void* const held = HC::LocalHeld();
    UE_LOGI("bury-drill: %s: the hold is granted: the hand holds %ls, %s the hand lane takes (a prop_C descendant)", ArmName(),
            held && R::IsLive(held) ? R::ClassNameOf(held).c_str() : L"nothing", ue_wrap::prop::IsDescendantOfProp(held) ? "one" : "not one");
    Go(Step::Hand);
}

// The item is in the hand and the hand lane has told the host (the hold goes to the host ahead of the ask): the client walks back to its stand,
// the hole within its reach, carrying it.
void Hand() {
    if (g_mode == Mode::ShovelFill) {   // the shovel comes into the hand, and the client walks to the carry's distance from the hole, past it from the mound
        if (!g_handTaken) {
            g_handTaken = true;
            if (!coop::dev::drill_hand::TakeIntoHandNow(L"shovel", L"prop_shovel_C")) Say(RV::Outcome::Invalid, "a shovel did not come into the hand");
            return;
        }
        const ue_wrap::FVector mound = g_mounds.At();
        const float dx = g_targetAt.X - mound.X, dy = g_targetAt.Y - mound.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (!(len > 1.f)) return Say(RV::Outcome::Invalid, "the hole stands on its mound's centre");
        // The landing's fall is read from where the client stands now, by the mound, on ground near the stand's.
        ue_wrap::FVector now{};
        void* const me = coop::players::Registry::Get().Local();
        if (!me || !E::TryGetActorLocation(me, now)) return Say(RV::Outcome::Invalid, "the client's own place does not read before the walk to its stand");
        float lf = 0.f, lr = 0.f;
        if (!Landing(g_targetAt.Z - now.Z, lf, lr)) return Say(RV::Outcome::Invalid, "the hole stands above the throw's apex from the mound");
        const float land = std::sqrt(lf * lf + lr * lr);
        const ue_wrap::FVector place{g_targetAt.X + dx / len * land, g_targetAt.Y + dy / len * land, g_stand.Z};
        StartWalk(place, kStandReachCm, true, nullptr);
        UE_LOGI("bury-drill: shovel_fill: the client walks to %.0f %.0f %.0f, %.0f cm from the hole's centre on the side away from its mound, shovel in hand",
                static_cast<double>(place.X), static_cast<double>(place.Y), static_cast<double>(place.Z), static_cast<double>(land));
        return Go(Step::Return);
    }
    if (g_mode == Mode::PileFill) {   // the clump is the host's, in its puppet's hand: the client's own hand holds nothing, and the walk keeps the carry
        StartWalk(g_stand, kBackReachCm, true, nullptr);
        UE_LOGI("bury-drill: pile_fill: the client walks back to its stand at %.0f %.0f %.0f carrying the clump", static_cast<double>(g_stand.X),
                static_cast<double>(g_stand.Y), static_cast<double>(g_stand.Z));
        return Go(Step::Return);
    }
    void* const held = HC::LocalHeld();
    if (!held) return;
    // The hand lane announces only a prop_C descendant.
    if (ue_wrap::prop::IsDescendantOfProp(held) && !coop::hand_item::OwnAnnounced(L"prop_paper_C")) return;
    StartWalk(g_stand, kBackReachCm, true, nullptr);
    UE_LOGI("bury-drill: %s: the client walks back to its stand at %.0f %.0f %.0f with the item in its hand", ArmName(), static_cast<double>(g_stand.X),
            static_cast<double>(g_stand.Y), static_cast<double>(g_stand.Z));
    Go(Step::Return);
}

bool ReadFillBox(void* hole, ue_wrap::FVector& centre, ue_wrap::FVector& half);

// shovel_fill, once at the stand: the landing for the fall from where the walk really ended to the fill box, against the stand's distance.
// The facing turns the landing about the hole but cannot change its distance, and the stand was placed from the mound's height, so a
// stand more than kRingSlackCm off the landing's ring takes one short step onto it. True while that step walks.
bool StepOntoRing() {
    g_ringStepped = true;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector mine{}, boxAt{}, boxHalf{};
    if (!me || !E::TryGetActorLocation(me, mine)) return false;
    const ue_wrap::FVector aim = ReadFillBox(g_targetActor.Get(), boxAt, boxHalf) ? boxAt : g_targetAt;
    float lf = 0.f, lr = 0.f;
    if (!Landing(aim.Z - mine.Z, lf, lr)) return false;   // PickDigPoint says it
    const float land = std::sqrt(lf * lf + lr * lr);
    const float dx = mine.X - aim.X, dy = mine.Y - aim.Y;
    const float away = std::sqrt(dx * dx + dy * dy);
    if (!(away > 1.f) || std::fabs(away - land) <= kRingSlackCm) return false;
    const ue_wrap::FVector ring{aim.X + dx / away * land, aim.Y + dy / away * land, mine.Z};
    StartWalk(ring, kRingReachCm, true, nullptr, kRingWalkDeadlineS);
    UE_LOGI("bury-drill: shovel_fill: the stand is %.0f cm from the hole's centre and the landing %.0f cm off (%.0f cm up): a step onto that ring",
            static_cast<double>(away), static_cast<double>(land), static_cast<double>(aim.Z - mine.Z));
    return true;
}

void Return() {
    switch (PollWalk()) {
    case Walked::Walking: return;
    case Walked::Failed:
        if (g_mode == Mode::ShovelFill && g_ringStepped) break;   // the step onto the ring is a refinement: the swing goes from where it ended
        return Say(RV::Outcome::Invalid, "the director's walk back to the stand failed or ran out of its deadline");
    case Walked::Arrived: break;
    }
    if (g_mode == Mode::ShovelFill && !g_ringStepped && StepOntoRing()) return;
    Go(g_mode == Mode::Bury ? Step::Act : Step::Aim);
}

// shovel_fill: the ground the swing's dig takes, 40 to 70 cm ahead of the client's own place along the facing whose landing (Landing, for the fall
// from where the walk really ended to the fill box) falls on the hole's centre, nearest first. The facing is about 91 degrees right of the line to the
// hole, so the dig lies beside it. Each point is judged by the host's own read of the dig's ground (the game's trace conditions): the hole itself
// is no such ground. False with the verdict said.
// The hole's fill box (dirthole_C::Box, whose begin-overlap with a prop_dirtball_C is the game's fill: dirthole.cpp:730): its world centre and
// scaled half-extent. The actor's bounds take the mound mesh too, so they are no measure of where the dirt must land.
bool ReadFillBox(void* hole, ue_wrap::FVector& centre, ue_wrap::FVector& half) {
    const int32_t off = hole ? R::FindPropertyOffset(R::ClassOf(hole), L"Box") : -1;
    void* comp = nullptr;
    if (off >= 0) std::memcpy(&comp, static_cast<const char*>(hole) + off, sizeof(comp));
    void* const fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"GetScaledBoxExtent") : nullptr;
    ue_wrap::ParamFrame frame(fn);
    if (!comp || !fn || !frame.valid() || !ue_wrap::Call(comp, frame) || !E::TryGetComponentLocation(comp, centre)) return false;
    half = frame.Get<ue_wrap::FVector>(L"ReturnValue");
    return true;
}

bool PickDigPoint(const ue_wrap::FVector& mine) {
    // The landing is aimed at the fill box's centre when it reads, else at the hole's place.
    ue_wrap::FVector boxAt{}, boxHalf{};
    const bool box = ReadFillBox(g_targetActor.Get(), boxAt, boxHalf);
    const ue_wrap::FVector aim = box ? boxAt : g_targetAt;
    if (box)
        UE_LOGI("bury-drill: shovel_fill: the hole's fill box stands %.0f cm from its place, half-extent %.0f x %.0f x %.0f cm",
                static_cast<double>(Dist({boxAt.X, boxAt.Y, g_targetAt.Z}, g_targetAt)), static_cast<double>(boxHalf.X), static_cast<double>(boxHalf.Y),
                static_cast<double>(boxHalf.Z));
    else
        UE_LOGI("bury-drill: shovel_fill: the hole's fill box did not read; the landing is aimed at the hole's place");
    const float dx = aim.X - mine.X, dy = aim.Y - mine.Y;
    const float away = std::sqrt(dx * dx + dy * dy);
    if (!(away > 1.f)) {
        Say(RV::Outcome::Invalid, "the client stands on the hole's centre");
        return false;
    }
    ue_wrap::FVector origin{}, extent{};
    const bool bounds = E::GetActorBounds(g_targetActor.Get(), false, origin, extent);
    // The facing a: the landing (forward, right) turned by a points along the line to the hole.
    float lf = 0.f, lr = 0.f;
    if (!Landing(aim.Z - mine.Z, lf, lr)) {
        Say(RV::Outcome::Invalid, "the hole's fill box stands above the throw's apex from the stand");
        return false;
    }
    g_landF = lf;
    g_landR = lr;
    const float a = std::atan2(dy, dx) - std::atan2(lr, lf);
    const float fx = std::cos(a), fy = std::sin(a);
    const float land = std::sqrt(lf * lf + lr * lr);
    UE_LOGI("bury-drill: shovel_fill: the client stands %.0f cm from the hole's centre (the predicted landing is %.0f cm off, for a fill box %.0f cm "
            "up); it faces yaw %.1f so the landing falls on the centre; the hole's bounds reach %.0f x %.0f cm%s", static_cast<double>(away),
            static_cast<double>(land), static_cast<double>(aim.Z - mine.Z),
            static_cast<double>(a) * 57.29577951308232, static_cast<double>(extent.X), static_cast<double>(extent.Y), bounds ? "" : " (unread)");
    int unreadable = 0, refused = 0;
    for (const float ahead : kDigAheadCm) {
        const ue_wrap::FVector at{mine.X + fx * ahead, mine.Y + fy * ahead, g_targetAt.Z};
        const H::GroundRead ground = H::GroundAt(at);
        if (ground.verdict == H::Ground::Takes) {
            g_digPoint = ground.point;
            g_digPointSet = true;
            UE_LOGI("bury-drill: shovel_fill: the dig's ground %.0f cm ahead is taken, at %.0f %.0f %.0f, %.0f cm from the hole's centre%s",
                    static_cast<double>(ahead), static_cast<double>(ground.point.X), static_cast<double>(ground.point.Y),
                    static_cast<double>(ground.point.Z), static_cast<double>(Dist({ground.point.X, ground.point.Y, g_targetAt.Z}, g_targetAt)),
                    ahead == kDigAheadCm[0] ? "" : " (the throw's numbers were measured with the dig at 40 cm: this view may throw otherwise)");
            return true;
        }
        UE_LOGI("bury-drill: shovel_fill: the dig's ground %.0f cm ahead (%.0f %.0f %.0f) is %s", static_cast<double>(ahead), static_cast<double>(at.X),
                static_cast<double>(at.Y), static_cast<double>(at.Z), ground.verdict == H::Ground::Refused ? "refused" : "unreadable");
        if (ground.verdict == H::Ground::Refused) ++refused;
        else ++unreadable;
    }
    char why[200];
    std::snprintf(why, sizeof(why), "no point 40 to 70 cm ahead of the stand is ground the dig takes (%d refused, %d unreadable)", refused, unreadable);
    Say(RV::Outcome::Invalid, why);
    return false;
}

// shovel_fill: aims the view at that ground, then swings once the shovel's hold is announced and the throw's hooks are live. The swing digs
// there and throws: the dirt it loaded lands at the measured place in the client's frame, which the facing put on the hole.
void AimShovel(void* me) {
    if (!g_targetActor.Alive()) return Say(RV::Outcome::Invalid, "the hole is gone before the swing");
    ue_wrap::FVector mine{};
    if (!E::TryGetActorLocation(me, mine)) return Say(RV::Outcome::Invalid, "the client's own place does not read at the stand");
    if (!g_digPointSet && !PickDigPoint(mine)) return;
    BD::FaceTowards(me, g_digPoint);
    if (!BD::ViewOn(g_digPoint) || !coop::hand_item::OwnAnnounced(L"prop_shovel_C") || !BDT::Arm()) return;
    void* const hit = E::ReadMainPlayerHitActor(me);
    UE_LOGI("bury-drill: shovel_fill: the view is on the dig's ground %.0f cm from the hole's centre; the player's look trace names %ls%s",
            static_cast<double>(Dist({g_digPoint.X, g_digPoint.Y, g_targetAt.Z}, g_targetAt)),
            hit && R::IsLive(hit) ? R::ClassNameOf(hit).c_str() : L"nothing", hit && hit == g_targetActor.Get() ? " (the target hole itself)" : "");
    g_acted = true;
    if (!coop::dev::bury_drill_dig::SwingShovel(me)) return Say(RV::Outcome::Invalid, "the shovel's playerHandUse_RMB did not resolve or its use was refused");
    UE_LOGI("bury-drill: shovel_fill: the client swung at hole %u from %.0f cm away (the dirt lands %.0f cm forward, %.0f cm right of its facing)",
            g_target, static_cast<double>(Dist({mine.X, mine.Y, g_targetAt.Z}, g_targetAt)), static_cast<double>(g_landF),
            static_cast<double>(g_landR));
    Go(Step::Wait);
}

// pile_fill: the fire press while carrying: the client's intercept asks the host for a hard throw along the camera.
void Aim(void* me) {
    if (!g_targetActor.Alive()) return Say(RV::Outcome::Invalid, "the hole is gone before the throw");
    BD::FaceTowards(me, g_targetAt);
    if (!BD::ViewOn(g_targetAt)) return;
    g_acted = true;
    if (!DR::PressInputEvent(me, g_firePress)) return Say(RV::Outcome::Invalid, "the fire press through the input stub did not run");
    UE_LOGI("bury-drill: pile_fill: the client threw the carried clump at hole %u with the fire press", g_target);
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

// pile_fill: the hole's end on both peers is the PASS, and the host's mark that its denial row refused the throw, with the hole standing, is the
// FAIL (the red): both are events, the host's answer to the throw being its mark or the hole's end. A throw that misses ends neither, and the
// arm's bound says INVALID.
void WaitPile() {
    std::string mark;
    if (PS::Peek(kPileRefusedMark, mark))
        return Say(RV::Outcome::Fail, "the host refused the client's throw of the carried clump and the hole stands");
    if (g_goneSeen) return Say(RV::Outcome::Pass, "the client's thrown clump ended the hole on both peers by the host's overlap");
}

// shovel_fill: the arm's events. The throw refused is INVALID with the host's reason, and so is a swing whose dig took no ground. The throw taken is followed on the ordered lane by the
// barrier, a Dig ask for a far place the host refuses. The hole's end with the host's ball born is the PASS; the host's mark of its ball's
// end with the target hole standing is INVALID (the dirt did not enter the box), and its text says how far the ball ended from the hole.
void WaitShovel(void* me) {
    uint8_t reason = 0;
    if (BDT::ThrowRefused(reason)) {
        char why[120];
        std::snprintf(why, sizeof(why), "the host refused the throw as %s", ReasonName(reason));
        return Say(RV::Outcome::Invalid, why);
    }
    // The swing's dig took no ground (the shovel holds no dirt once the dig notify ran): the game plays its miss section, no 'dirt' notify comes
    // and nothing is thrown. Known at the dig notify, so said now, never after the bound.
    if (const char* const why = BDT::DigInvalidWhy()) return Say(RV::Outcome::Invalid, why);
    if (BDT::SwingEndedUnthrown()) return Say(RV::Outcome::Invalid, "the swing's montage ended and the game never threw the dirt on the shovel");
    if (BDT::ThrowSeen() && g_barrierId == 0) {
        ue_wrap::FVector mine{};
        if (!E::TryGetActorLocation(me, mine)) return Say(RV::Outcome::Invalid, "the client's own place does not read for the barrier ask");
        coop::net::BuryDigAskPayload p{};
        p.op = coop::net::bury_ask_op::kDig;
        p.place[0] = mine.X + kBarrierFarCm;
        p.place[1] = mine.Y;
        p.place[2] = mine.Z;
        g_barrierId = coop::bury_dig_client::SendAsk(p);
        if (g_barrierId == 0) return Say(RV::Outcome::Invalid, "the barrier's Dig ask was not sent");
        UE_LOGI("bury-drill: shovel_fill: the throw %s; the barrier's Dig ask %u is sent", BDT::ThrowRequestId() != 0 ? "was asked of the host" : "was not asked", g_barrierId);
    }
    if (g_goneSeen && BDT::BallBorn()) return Say(RV::Outcome::Pass, "the swing's thrown dirt ended the host's hole on both peers");
    bool targetEnded = false;
    std::string mark;
    if (BDT::EndMark(targetEnded, mark) && !targetEnded && !g_goneSeen) {
        char why[700];
        std::snprintf(why, sizeof(why), "the thrown dirt did not enter the hole's box: the host's ball %s", mark.c_str());
        return Say(RV::Outcome::Invalid, why);
    }
}

}  // namespace

void TickClient(Mode mode, uint64_t now) {
    if (g_step == Step::Done) return;
    g_mode = mode;
    Hooked();
    if (g_step == Step::Done) return;   // the hooks could not all be set
    void* const me = coop::players::Registry::Get().Local();
    if (g_step == Step::WaitReady) {
        if (!me || !BHC::DrainApplied() || !coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(Step::Pick);
    }
    if (now - g_stepMs > kBoundMs) return Say(RV::Outcome::Invalid, "a step did not end within its bound");
    if (!me) return;
    switch (g_step) {
    case Step::Pick: return Pick(me);
    case Step::Walk: return Walk(me);
    case Step::WaitHole: return WaitHole();
    case Step::Item: return WaitItem(me);
    case Step::Fetch: return Fetch(me);
    case Step::HoldWait: return HoldWait();
    case Step::Hand: return Hand();
    case Step::Return: return Return();
    case Step::Aim: return g_mode == Mode::ShovelFill ? AimShovel(me) : Aim(me);
    case Step::Act: return Act(me);
    case Step::Wait:
        if (g_mode == Mode::PileFill) return WaitPile();
        if (g_mode == Mode::ShovelFill) return WaitShovel(me);
        return;   // bury: bury_drill's pulled continuation says the verdict at the mound's end
    default: return;
    }
}

void MarkStand(const Stand& st) {
    char line[200];
    std::snprintf(line, sizeof(line), "%.2f %.2f %.2f %.2f %.2f %.2f", static_cast<double>(st.mound.X), static_cast<double>(st.mound.Y),
                  static_cast<double>(st.mound.Z), static_cast<double>(st.player.X), static_cast<double>(st.player.Y),
                  static_cast<double>(st.player.Z));
    PS::Mark(kStandMark, line);
}

void OnDisconnect() {
    g_mounds.Reset();
    CancelWalk();
    g_step = Step::WaitReady;
    g_hooked = g_acted = g_goneSeen = g_stood = g_handTaken = g_ringStepped = false;
    g_stepMs = 0;
    g_target = g_restTicks = g_itemEid = g_barrierId = 0;
    g_ownCount = 0;
    g_itemLast = g_stand = g_digPoint = ue_wrap::FVector{};
    g_digPointSet = false;
    detail::ResetHost();
    g_targetActor.Reset();
}

}  // namespace coop::dev::bury_drill_use
