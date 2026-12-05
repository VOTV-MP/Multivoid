// coop/dev/bury_drill_use.cpp -- see coop/dev/bury_drill_use.h.

#include "coop/dev/bury_drill_use.h"

#include "build_probe_detail.h"   // FaceTowards, ViewOn (src/coop/dev)
#include "drive_drill_verbs.h"    // Throw (src/coop/dev)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/bury_mound_walk.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_use_client.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_item.h"
#include "ue_wrap/world/dirthole_use.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::bury_drill_use {
namespace {

namespace RV  = coop::rig_verdict;
namespace PS  = harness::autotest::peer_signal;
namespace H   = ue_wrap::dirthole_hole;
namespace D   = ue_wrap::dirthole_item;
namespace DU  = ue_wrap::dirthole_use;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace OI  = ue_wrap::object_index;

namespace MW  = coop::dev::bury_mound_walk;
namespace HC  = coop::hand_carry;
namespace BHC = coop::bury_hole_client;
namespace BUC = coop::bury_use_client;
namespace BD  = coop::dev::build_probe::detail;
namespace DV  = coop::dev::drive_drill_verbs;

constexpr const char* kTag = "bury-drill";
constexpr uint64_t kBoundMs = 300000;      // a bound only says INVALID
constexpr float kBesideCm = 300.f;         // a hole born this close to the client's mound is the host's, dug for it (the rings reach 250 cm)
constexpr const char* kThrownMark = "bury_fill_thrown";          // the client's: the ball has left its hand
constexpr const char* kHostRestMark = "bury_fill_host_rest";     // the host's: its copy of the ball rests beside the standing hole
constexpr uint32_t kHostRestPolls = 8;     // consecutive host polls (250 ms each) a copy of the ball is at rest: a physics settle, no verdict clock
constexpr float kBallNearHoleCm = 600.f;   // the host's copy of the thrown ball is the dirtball nearest the hole within this
constexpr const char* kStandMark = "bury_use_stand";   // the client's mark: the mound it stands at and its own place, six numbers
constexpr float kRingsCm[] = {150.f, 250.f};   // the host's hole stands this far from the mound: outside its 40 cm reveal
constexpr int kBearings = 8;
constexpr float kStandReachCm = 230.f;     // the hole stands within this of the client: under the host's 300 cm reach, its puppet trailing its body
constexpr float kFarMinCm = 1800.f;        // the hostile arm's far hole stands beside a mound at least this far from the client's
constexpr size_t kFarCandidates = 6;       // the mounds one try of the far hole looks beside, nearest first (each is up to 16 line traces)
constexpr float kRestCmPerS = 5.f;         // a thrown ball slower than this is at rest: its physics has settled
constexpr uint32_t kRestTicks = 30;        // consecutive pump ticks at rest (the settle of a body, not a wait on a verdict)
constexpr uint32_t kNoHoleId = 0x00FFFFFFu;  // a hole id the host never gave (ids count up from 1): the fill arm's barrier names it

constexpr const char* kBallMark = "bury_use_ball";   // the host's: the element id of the dirtball it spawned for the client to pick up
constexpr float kBallRingsCm[] = {350.f, 450.f};   // the host's dirtball lies this far from the client's place, on a ring of kBearings
constexpr float kBallFromHoleCm = 300.f;           // and more than this from every hole, so it overlaps none
constexpr float kBallLiftCm = 40.f;                // the drop above the ground the ball is spawned at
constexpr float kBallStillCm = 1.f;                // the mirror moved less than this between two ticks: its fall has settled

enum class Step { WaitReady, Pick, Walk, WaitHole, Ball, HoldWait, Hand, Aim, Act, Wait, Done };

const char* StepName(Step s) {
    switch (s) {
    case Step::WaitReady: return "WaitReady";
    case Step::Pick:      return "Pick";
    case Step::Walk:      return "Walk";
    case Step::WaitHole:  return "WaitHole";
    case Step::Ball:      return "Ball";
    case Step::HoldWait:  return "HoldWait";
    case Step::Hand:      return "Hand";
    case Step::Aim:       return "Aim";
    case Step::Act:       return "Act";
    case Step::Wait:      return "Wait";
    case Step::Done:      return "Done";
    }
    return "?";
}

Mode g_mode = Mode::Fill;
Step g_step = Step::WaitReady;
bool g_hooked = false, g_handTaken = false, g_acted = false, g_goneSeen = false, g_consumed = false, g_stood = false;
bool g_overlapSeen = false, g_askAnswered = false;   // fill_thrown: the thrown ball overlapped the hole here; the fill ask was refused
uint8_t g_askReason = 0;
uint64_t g_stepMs = 0;
uint32_t g_target = 0, g_fillsBefore = 0, g_restTicks = 0, g_barrierId = 0, g_ballEid = 0;
uint32_t g_ownIds[8] = {};                 // the request ids of the asks this arm caused (the lane's use and fill asks); an answer to any other is not the arm's
size_t g_ownCount = 0;
ue_wrap::FVector g_ballLast{};             // the client's mirror of the host's dirtball, as it stood at the last tick
ue_wrap::CachedObjRef g_targetActor, g_ball;   // g_ball: the actor that left the hand at the throw
ue_wrap::FVector g_targetAt{};
MW::MoundWalk g_mounds;                    // the director's walk up to a mound, whose ground the dig takes
ue_wrap::save_record::SaveRecord g_record;   // fill: the held item's record, which the barrier ask carries

const char* ArmName() { return g_mode == Mode::Fill ? "fill" : g_mode == Mode::FillThrown ? "fill_thrown" : "bury"; }
const wchar_t* ItemRow() { return g_mode == Mode::Bury ? L"brick" : L"dirtball"; }
const wchar_t* ItemClass() { return g_mode == Mode::Bury ? L"prop_C" : L"prop_dirtball_C"; }

// The dev row of the fill_thrown arm's red: the client asks the host for no fill, resolved once.
bool FillAskOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_fill_ask_off);
    return s;
}

uint64_t InStepMs() {
    const uint64_t now = coop::net::NowMs();
    return g_stepMs != 0 && now >= g_stepMs ? now - g_stepMs : 0;
}

void Say(RV::Outcome o, const char* text) {
    UE_LOGI("bury-drill: %s: step %s ended after %llu ms: the verdict", ArmName(), StepName(g_step), static_cast<unsigned long long>(InStepMs()));
    g_mounds.Reset();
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

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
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
    if (g_consumed && !inHand) return Say(RV::Outcome::Pass, "the hole ended on both peers and the dirtball is gone from the client's hand (the host's Consumed)");
    if (inHand) return Say(RV::Outcome::Fail, "the hole ended and the dirtball is still in the client's hand when the host's next answer came: its Consumed did not destroy it");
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
    MarkStand(st);
    g_stood = true;
    UE_LOGI("bury-drill: %s: the client stands beside mound id %u; the host is told to dig beside it", ArmName(), g_mounds.Id());
    Go(Step::WaitHole);
}

void WaitHole() {
    if (g_target == 0) return;
    UE_LOGI("bury-drill: %s: the host's hole %u stands %.0f cm from the mound", ArmName(), g_target,
            static_cast<double>(Dist(g_targetAt, g_mounds.At())));
    Go(g_mode == Mode::FillThrown ? Step::Ball : Step::Hand);
}

// fill_thrown: the ball the client throws is a host prop, taken into the hand by the game's own pickup (mainPlayer's Hold Object, which a
// mirror asks of the host) the way a player picks one up. The host spawns a dirtball clear of every hole and marks its element id; the
// client waits for its mirror to settle, then picks it up.
void WaitBall(void* me) {
    if (g_ballEid == 0) {
        std::string text;
        if (!PS::Peek(kBallMark, text)) return;
        char* end = nullptr;
        const unsigned long eid = std::strtoul(text.c_str(), &end, 10);
        if (end == text.c_str() || eid == 0 || eid == coop::element::kInvalidId) return Say(RV::Outcome::Invalid, "the host's ball mark does not read");
        g_ballEid = static_cast<uint32_t>(eid);
        g_ballLast = ue_wrap::FVector{};
        g_restTicks = 0;
    }
    void* const ball = coop::element::LivePropActor(g_ballEid);
    ue_wrap::FVector at{};
    if (!ball || !E::TryGetActorLocation(ball, at)) return;   // its mirror is not here yet
    const bool still = Dist(at, g_ballLast) < kBallStillCm && !coop::prop_drive_stream::IsParked(ball);
    g_ballLast = at;
    g_restTicks = still ? g_restTicks + 1 : 0;
    if (g_restTicks < kRestTicks) return;
    g_restTicks = 0;
    // A mirror's hold is asked of the host and ends a round trip after the call: the call itself answers false with the act pending.
    if (!DV::Hold(me, ball) && coop::prop_act_request::dev::PendingId() == 0)
        return Say(RV::Outcome::Invalid, "the game's own pickup did not take the host's dirtball");
    UE_LOGI("bury-drill: fill_thrown: the client picks up the host's dirtball (prop %u) with the game's own hold", g_ballEid);
    g_handTaken = true;
    Go(Step::HoldWait);
}

void HoldWait() {
    if (coop::prop_act_request::dev::PendingId() != 0) return;
    Go(Step::Hand);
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
    g_barrierId = BUC::SendUse(kNoHoleId, g_record);
    if (g_barrierId == 0) return Say(RV::Outcome::Invalid, "the barrier ask was not sent");
    AddOwnAsk(g_barrierId);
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

// A hole of the game's own spawn beside `mound`: the first of two rings (150 and 250 cm, eight bearings each) where the dig's ground trace
// takes the ground within 200 cm of the mound's height, and, when `player` is given, within the client's reach of it.
void* StageAround(const ue_wrap::FVector& mound, const ue_wrap::FVector* player) {
    for (const float r : kRingsCm)
        for (int i = 0; i < kBearings; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBearings);
            const H::GroundRead g = H::GroundAt({mound.X + r * std::cos(a), mound.Y + r * std::sin(a), mound.Z});
            if (g.verdict != H::Ground::Takes || std::fabs(g.point.Z - mound.Z) >= 200.f) continue;
            if (player && Dist(g.point, *player) > kStandReachCm) continue;
            H::Hole h;
            h.at = g.point;
            h.matType = g.matType;
            void* const hole = H::Spawn(h);
            if (!hole) continue;
            UE_LOGI("bury-drill: the host dug a hole of its own at %.0f %.0f %.0f (%.0f cm from the mound at %.0f %.0f %.0f)",
                    static_cast<double>(g.point.X), static_cast<double>(g.point.Y), static_cast<double>(g.point.Z), static_cast<double>(r),
                    static_cast<double>(mound.X), static_cast<double>(mound.Y), static_cast<double>(mound.Z));
            return hole;
        }
    return nullptr;
}

// One instance of the dirtball class the host holds, as a ball a hole's box takes, nearest to `at` within kBallNearHoleCm; the puppet's
// own hand-held display is not a thrown ball.
struct BallPick {
    ue_wrap::FVector at;
    void* skip;
    void* best;
    float bestDist;
};

uint32_t g_hostRest = 0;
bool g_thrownSeen = false, g_hostRestMarked = false;
bool g_ballOffered = false, g_ballMarked = false;   // the host spawned the client's dirtball; its element id is marked
ue_wrap::CachedObjRef g_offeredBall;

// A spot for the client's dirtball on a ring round the client's place: ground the dig takes (a spawn there falls to rest), and more than
// kBallFromHoleCm from every hole the world holds, the staged one and any older one, so the ball overlaps none. False when no point has both.
bool BallSpot(const Stand& st, ue_wrap::FVector& out) {
    std::vector<void*> holes;
    H::LiveHoles(holes);
    for (const float r : kBallRingsCm)
        for (int i = 0; i < kBearings; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBearings);
            const H::GroundRead g = H::GroundAt({st.player.X + r * std::cos(a), st.player.Y + r * std::sin(a), st.player.Z});
            if (g.verdict != H::Ground::Takes || std::fabs(g.point.Z - st.player.Z) >= 200.f) continue;
            bool clear = true;
            for (void* hole : holes) {
                H::Hole h;
                if (H::Read(hole, h) && Dist(h.at, g.point) <= kBallFromHoleCm) clear = false;
            }
            if (!clear) continue;
            out = {g.point.X, g.point.Y, g.point.Z + kBallLiftCm};
            return true;
        }
    return false;
}

}  // namespace

HostBall HostOfferBall() {
    if (g_ballMarked) return HostBall::Offered;
    if (g_ballOffered && !g_offeredBall.Alive()) return HostBall::Lost;
    if (!g_ballOffered) {
        Stand st;
        void* const cls = OI::ClassByName(L"prop_dirtball_C");
        if (!cls || !ReadStand(st)) return HostBall::Wait;
        ue_wrap::FVector at{};
        if (!BallSpot(st, at)) return HostBall::NoSpot;
        void* const ball = E::SpawnActor(cls, at);
        if (!ball) return HostBall::Lost;
        g_offeredBall.Set(ball);
        g_ballOffered = true;
        UE_LOGI("bury-drill: fill_thrown: the host spawned a dirtball at %.0f %.0f %.0f, more than %.0f cm from every hole, for the client to pick up",
                static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(kBallFromHoleCm));
        return HostBall::Wait;
    }
    void* const ac = g_offeredBall.Get();
    const coop::element::ElementId eid = ac ? coop::element::Registry::Get().EidForActor(ac) : coop::element::kInvalidId;
    if (eid == coop::element::kInvalidId || eid == 0) return HostBall::Wait;   // the prop lane has not minted its element id yet
    PS::Mark(kBallMark, std::to_string(eid));
    g_ballMarked = true;
    UE_LOGI("bury-drill: fill_thrown: the host's dirtball is prop %u: named to the client", static_cast<uint32_t>(eid));
    return HostBall::Offered;
}

bool HostWatchThrown(void* hole) {
    if (g_hostRestMarked) return true;
    if (!hole) return true;   // the hole has ended: the client's own end decides
    if (!g_thrownSeen) {
        std::string unused;
        if (!PS::Peek(kThrownMark, unused)) return false;
        g_thrownSeen = true;
    }
    ue_wrap::FVector holeAt{};
    void* const cls = OI::ClassByName(L"prop_dirtball_C");
    if (!cls || !E::TryGetActorLocation(hole, holeAt)) return false;
    BallPick pick{holeAt, nullptr, nullptr, kBallNearHoleCm};
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    E::MainPlayerGrabState gs{};
    if (rp && rp->valid() && E::ReadMainPlayerGrabState(rp->GetActor(), gs)) pick.skip = gs.holdingActor;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        BallPick& p = *static_cast<BallPick*>(ctx);
        ue_wrap::FVector at{};
        if (obj == p.skip || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
        const float d = Dist(at, p.at);
        if (d < p.bestDist) {
            p.bestDist = d;
            p.best = obj;
        }
    }, &pick);
    if (!pick.best) {
        g_hostRest = 0;
        return false;
    }
    const ue_wrap::FVector v = E::GetActorVelocity(pick.best);
    g_hostRest = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) < kRestCmPerS ? g_hostRest + 1 : 0;
    if (g_hostRest < kHostRestPolls) return false;
    g_hostRestMarked = true;
    PS::Mark(kHostRestMark);
    UE_LOGI("bury-drill: fill_thrown: the host's copy of the thrown ball rests %.0f cm from its hole and the hole stands", static_cast<double>(pick.bestDist));
    return true;
}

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
    case Step::Ball: return WaitBall(me);
    case Step::HoldWait: return HoldWait();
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

void MarkStand(const Stand& st) {
    char line[200];
    std::snprintf(line, sizeof(line), "%.2f %.2f %.2f %.2f %.2f %.2f", static_cast<double>(st.mound.X), static_cast<double>(st.mound.Y),
                  static_cast<double>(st.mound.Z), static_cast<double>(st.player.X), static_cast<double>(st.player.Y),
                  static_cast<double>(st.player.Z));
    PS::Mark(kStandMark, line);
}

bool ReadStand(Stand& out) {
    std::string text;
    if (!PS::Peek(kStandMark, text)) return false;
    float v[6];
    const char* p = text.c_str();
    for (float& f : v) {
        char* end = nullptr;
        f = std::strtof(p, &end);
        if (end == p) return false;
        p = end;
    }
    while (*p == ' ') ++p;
    if (*p != 0) return false;
    out.mound = ue_wrap::FVector{v[0], v[1], v[2]};
    out.player = ue_wrap::FVector{v[3], v[4], v[5]};
    return true;
}

void* StageNear(const Stand& st) { return StageAround(st.mound, &st.player); }

bool StageFar(const Stand& st) {
    std::vector<void*> held;
    if (!D::ReadHeld(held)) return false;
    struct Cand {
        ue_wrap::FVector at;
        float dist;
    };
    std::vector<Cand> cands;
    for (void* actor : held) {
        D::Mound m;
        if (D::ReadPartial(actor, m) != D::ReadState::Whole || m.grab) continue;
        const float d = Dist(m.at, st.mound);
        if (d >= kFarMinCm) cands.push_back({m.at, d});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    if (cands.size() > kFarCandidates) cands.resize(kFarCandidates);
    for (const Cand& c : cands)
        if (StageAround(c.at, nullptr)) return true;
    return false;
}

void OnDisconnect() {
    g_mounds.Reset();
    g_step = Step::WaitReady;
    g_hooked = g_handTaken = g_acted = g_goneSeen = g_consumed = g_overlapSeen = g_askAnswered = g_stood = false;
    g_stepMs = 0;
    g_askReason = 0;
    g_target = g_fillsBefore = g_restTicks = g_barrierId = g_ballEid = 0;
    g_ownCount = 0;
    g_ballLast = ue_wrap::FVector{};
    g_hostRest = 0;
    g_ballOffered = g_ballMarked = false;
    g_offeredBall.Reset();
    g_thrownSeen = g_hostRestMarked = false;
    g_targetActor.Reset();
    g_ball.Reset();
    g_record = ue_wrap::save_record::SaveRecord{};
}

}  // namespace coop::dev::bury_drill_use
