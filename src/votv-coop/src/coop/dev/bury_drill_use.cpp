// coop/dev/bury_drill_use.cpp -- see coop/dev/bury_drill_use.h.

#include "coop/dev/bury_drill_use.h"

#include "build_probe_detail.h"   // FaceTowards, ViewOn (src/coop/dev)
#include "bury_drill_use_detail.h"   // the marks and Dist both halves use (src/coop/dev)
#include "drive_drill_verbs.h"    // Throw (src/coop/dev)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/bury_mound_walk.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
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
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_use_client.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_use.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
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

using detail::Dist;
using detail::kItemMark;
using detail::kHostRestMark;
using detail::kRestCmPerS;
using detail::kStandMark;
using detail::kThrownMark;

constexpr const char* kTag = "bury-drill";

// The pile_fill arm's presses, the game's own input events: the use press grabs the pile the player looks at (the client's intercept sends the grab
// to the host), and the fire press throws the clump carried, along the camera (the intercept sends the hard throw).
DR::InputStub g_usePress{L"InpActEvt_use_K2Node_InputActionEvent_41"};
DR::InputStub g_firePress{L"InpActEvt_fire_K2Node_InputActionEvent_58"};
using detail::kPileRefusedMark;
constexpr uint64_t kBoundMs = 300000;      // a bound only says INVALID
constexpr float kBesideCm = 300.f;         // a hole born this close to the client's mound is the host's, dug for it (the rings reach 250 cm)
constexpr uint32_t kRestTicks = 30;        // consecutive pump ticks at rest (the settle of a body, not a wait on a verdict)
constexpr uint32_t kNoHoleId = 0x00FFFFFFu;  // a hole id the host never gave (ids count up from 1): the fill arm's barrier names it

constexpr float kItemStillCm = 1.f;                // the mirror moved less than this between two ticks: its fall has settled
constexpr float kItemReachCm = 70.f;               // the director stops this far from the item: a hand's reach
constexpr float kBackReachCm = 50.f;               // and this far from the stand: the host's reach to the hole is 300 cm and its puppet trails the body
constexpr int kItemWalkDeadlineS = 120;            // a walk of a few metres; a bound only says INVALID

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

Mode g_mode = Mode::Fill;
Step g_step = Step::WaitReady;
bool g_hooked = false, g_acted = false, g_goneSeen = false, g_consumed = false, g_stood = false;
bool g_overlapSeen = false, g_askAnswered = false;   // fill_thrown: the thrown ball overlapped the hole here; the fill ask was refused
uint8_t g_askReason = 0;
uint64_t g_stepMs = 0;
uint32_t g_target = 0, g_fillsBefore = 0, g_restTicks = 0, g_barrierId = 0, g_itemEid = 0;
uint32_t g_ownIds[8] = {};                 // the request ids of the asks this arm caused (the lane's use and fill asks); an answer to any other is not the arm's
size_t g_ownCount = 0;
ue_wrap::FVector g_itemLast{};             // the client's mirror of the host's item, as it stood at the last tick
ue_wrap::FVector g_stand{};                // where the client stood beside the mound: the walk back ends there
std::shared_ptr<DR::BackgroundWalk> g_walk;   // the director's walk to the item, or back to the stand
ue_wrap::CachedObjRef g_targetActor, g_ball;   // g_ball: the actor that left the hand at the throw
ue_wrap::FVector g_targetAt{};
MW::MoundWalk g_mounds;                    // the director's walk up to a mound, whose ground the dig takes

const char* ArmName() { return g_mode == Mode::Fill ? "fill" : g_mode == Mode::FillThrown ? "fill_thrown" : g_mode == Mode::PileFill ? "pile_fill" : "bury"; }
const wchar_t* ItemClass() { return g_mode == Mode::Bury ? L"prop_paper_C" : L"prop_dirtball_C"; }

// The dev row of the fill_thrown arm's red: the client asks the host for no fill, resolved once.
bool FillAskOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_fill_ask_off);
    return s;
}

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
    if (!g_stood || g_target != 0 || !H::Read(actor, h) || Dist(h.at, g_mounds.At()) > kBesideCm) return;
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

// fill: the host's Consumed comes on the ordered lane before the answer to the barrier ask, so by that answer the hand is what it will be.
void JudgeFill() {
    void* const held = HC::LocalHeld();
    const bool inHand = held && R::IsLive(held);
    if (g_consumed && !inHand) return Say(RV::Outcome::Pass, "the hole ended on both peers, the host said Consumed and the dirtball is gone from the client's hand");
    if (inHand) return Say(RV::Outcome::Fail, "the hole ended and the dirtball is still in the client's hand when the host's next answer came: the host's destroy of its ball did not reach it");
    Say(RV::Outcome::Fail, "the hole ended and the hand is empty, but no Consumed came before the host's next answer");
}

void OnAnswer(uint32_t requestId, bool consumed, uint8_t reason) {
    if (g_step == Step::Done) return;
    if (!IsOwnAsk(requestId)) {   // an ask the arm did not cause (a ball overlapping a hole copy on its own) is not the arm's to judge
        UE_LOGI("bury-drill: %s: the host's answer to request %u is not one of this arm's own asks: ignored", ArmName(), requestId);
        return;
    }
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

// The lane sent an ask: the arm's own when its Act or Throw step is the cause, which is after g_acted is set and on its hole.
void OnAsk(uint32_t requestId, uint32_t holeId, void* /*ball*/) {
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
    BUC::SetOverlapHook(&OnOverlap);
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
    Go(Step::Item);
}

// The director's walks of this half: to the item, and back to the stand. State 0 walks, 1 arrived, 2 failed or ran out of its deadline.
enum class Walked { Walking, Arrived, Failed };

// `carry` keeps what the hand holds: the way back runs with the item in the hand, which the walk-to set's ClearHand would drop.
void StartWalk(const ue_wrap::FVector& to, float reachCm, bool carry, void* through) {
    CancelWalk();
    g_walk = DR::StartBackgroundWalk(to, reachCm, kItemWalkDeadlineS, carry, through);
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
    if (g_mode == Mode::PileFill) {   // the clump is the host's, in its puppet's hand: the client's own hand holds nothing, and the walk keeps the carry
        StartWalk(g_stand, kBackReachCm, true, nullptr);
        UE_LOGI("bury-drill: pile_fill: the client walks back to its stand at %.0f %.0f %.0f carrying the clump", static_cast<double>(g_stand.X),
                static_cast<double>(g_stand.Y), static_cast<double>(g_stand.Z));
        return Go(Step::Return);
    }
    void* const held = HC::LocalHeld();
    if (!held) return;
    // The hand lane announces only a prop_C descendant. A dirtball (prop_dirtball_C, a garbageClump AActor) has nothing to announce: the fill
    // arm's use of it is the lane's UseCarried ask, which names the ball by its prop eid and carries no record, and fill_thrown's ask reads no hand.
    if (ue_wrap::prop::IsDescendantOfProp(held)) {
        if (!coop::hand_item::OwnAnnounced(ItemClass())) return;
    } else if (g_mode == Mode::Fill && !DU::IsDirtball(held)) {
        return Say(RV::Outcome::Invalid, "the held actor is neither a hand-carry item nor a dirtball the hole's verb takes");
    }
    StartWalk(g_stand, kBackReachCm, true, nullptr);
    UE_LOGI("bury-drill: %s: the client walks back to its stand at %.0f %.0f %.0f with the item in its hand", ArmName(), static_cast<double>(g_stand.X),
            static_cast<double>(g_stand.Y), static_cast<double>(g_stand.Z));
    Go(Step::Return);
}

void Return() {
    switch (PollWalk()) {
    case Walked::Walking: return;
    case Walked::Failed: return Say(RV::Outcome::Invalid, "the director's walk back to the stand failed or ran out of its deadline");
    case Walked::Arrived: break;
    }
    Go(g_mode == Mode::FillThrown || g_mode == Mode::PileFill ? Step::Aim : Step::Act);
}

void Aim(void* me) {
    if (!g_targetActor.Alive()) return Say(RV::Outcome::Invalid, "the hole is gone before the throw");
    BD::FaceTowards(me, g_targetAt);
    if (!BD::ViewOn(g_targetAt)) return;
    if (g_mode == Mode::PileFill) {   // the fire press while carrying: the client's intercept asks the host for a hard throw along the camera
        g_acted = true;
        if (!DR::PressInputEvent(me, g_firePress)) return Say(RV::Outcome::Invalid, "the fire press through the input stub did not run");
        UE_LOGI("bury-drill: pile_fill: the client threw the carried clump at hole %u with the fire press", g_target);
        return Go(Step::Wait);
    }
    g_ball.Set(HC::LocalHeld());   // the actor that leaves the hand at the throw is the thrown ball
    g_fillsBefore = BUC::FillsAsked();
    g_acted = true;   // the throw's own asks (OnAsk) count from here, since the ball's overlap can come inside the call
    if (!DV::Throw(me)) return Say(RV::Outcome::Invalid, "throwHoldingProp did not run");
    PS::Mark(kThrownMark);   // the host starts watching its own copy of the ball
    UE_LOGI("bury-drill: fill_thrown: the client threw its dirtball at hole %u (the fill ask is %s)", g_target, FillAskOff() ? "off by the red" : "on");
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
    g_barrierId = BUC::SendUseCarried(kNoHoleId, g_itemEid);
    if (g_barrierId == 0) return Say(RV::Outcome::Invalid, "the barrier ask was not sent");
    AddOwnAsk(g_barrierId);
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

// fill_thrown: the hole's end is the PASS (or INVALID under the red), the client's own overlap PRE on the hole copy is the hit that happened,
// and the HOST's mark that its own copy of the ball rests beside the still standing hole (HostWatchThrown) is the FAIL: the host's own
// overlap and its answer to the ask have both had their say by then. The client's ball at rest with no overlap is a throw that missed,
// never a FAIL.
void WaitThrown() {
    if (g_goneSeen) {
        const bool asked = BUC::FillsAsked() > g_fillsBefore;
        if (FillAskOff()) return Say(RV::Outcome::Invalid, "the hole ended with no fill asked: the host's own overlap filled it, so the red proves nothing");
        return Say(RV::Outcome::Pass, asked ? "the hole ended after the client's Fill ask was made (the host's own overlap may have raced it: its end-of-session "
                                              "line counts which ran)"
                                            : "the hole ended with no Fill ask made: the host's own overlap filled it");
    }
    std::string mark;
    if (g_overlapSeen && PS::Peek(kHostRestMark, mark)) {
        const bool asked = BUC::FillsAsked() > g_fillsBefore;
        char ask[80];
        if (g_askAnswered) std::snprintf(ask, sizeof(ask), "the host refused the Fill ask as %s", ReasonName(g_askReason));
        else std::snprintf(ask, sizeof(ask), "%s", asked ? "the Fill ask was made and got no answer" : "no Fill ask was made");
        char why[260];
        std::snprintf(why, sizeof(why), "the thrown ball overlapped the hole here and the host's own copy of it rests beside the standing hole: %s and its own overlap did not fill it", ask);
        return Say(RV::Outcome::Fail, why);
    }
    void* const ball = g_ball.Get();
    if (!ball) return;   // the ball is gone: the hole's end follows it
    const ue_wrap::FVector v = E::GetActorVelocity(ball);
    const bool slow = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) < kRestCmPerS;
    g_restTicks = slow ? g_restTicks + 1 : 0;
    if (g_restTicks < kRestTicks) return;
    if (!g_overlapSeen) return Say(RV::Outcome::Invalid, "the thrown ball came to rest and never overlapped the hole copy here: the throw missed");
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
    case Step::Aim: return Aim(me);
    case Step::Act: return Act(me);
    case Step::Wait:
        if (g_mode == Mode::Fill) return WaitFill();
        if (g_mode == Mode::FillThrown) return WaitThrown();
        if (g_mode == Mode::PileFill) return WaitPile();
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
    g_hooked = g_acted = g_goneSeen = g_consumed = g_overlapSeen = g_askAnswered = g_stood = false;
    g_stepMs = 0;
    g_askReason = 0;
    g_target = g_fillsBefore = g_restTicks = g_barrierId = g_itemEid = 0;
    g_ownCount = 0;
    g_itemLast = g_stand = ue_wrap::FVector{};
    detail::ResetHost();
    g_targetActor.Reset();
    g_ball.Reset();
}

}  // namespace coop::dev::bury_drill_use
