// coop/world/bury/bury_dig_host.cpp -- see coop/world/bury/bury_dig_host.h.

#include "coop/world/bury/bury_dig_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_history.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_hole.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace coop::bury_dig_host {
namespace {

namespace N  = coop::net;
namespace H  = ue_wrap::dirthole_hole;
namespace RF = coop::requester_feedback;

constexpr const wchar_t* kShovelClass = L"prop_shovel_C";
constexpr const wchar_t* kRakeClass = L"prop_rake_C";
// The dig's reach: 500 cm IN TOTAL from the sender's puppet to the place, no pose pad on top. The game's own reach is mainPlayer.armLength,
// whose default is 200 cm (mainPlayer.cpp:33) and which the held weapon's data-table row overwrites (mainPlayer.cpp:14960), so the
// shovel's own was not read from the table; the rest of the 500 cm allows the host's copy of the sender to trail its body and the camera
// to stand above the actor root. The reach is measured here and not through IntentTarget, whose pad (coop::element::kPoseStalenessUU,
// 600 cm) would make it 1100 cm.
constexpr float kReachUU = 500.f;
constexpr uint64_t kMinGapMs = 300;       // between one sender's granted digs
constexpr size_t kMaxHoles = 64;          // a sender's living holes
constexpr float kGroundTolCm = 50.f;      // how far the host's trace may meet the ground from the asked place
constexpr uint64_t kSayMs = 10000;        // a refusal is said once per sender per this
constexpr size_t kIntervalLogs = 32;      // the honest interval is logged for this many asks a session
constexpr N::IntentBudget kAnswerBudget{4.f, 2.f};   // a sender's answers: a flood of asks is answered a few a second
// A sender's asks, charged before anything is judged, as the miners' and the hand's lanes charge theirs: a dig is one swing's notify, and
// the judge's own pace grants at most 3.3 a second (kMinGapMs), so an honest client's asks, refused ones included, stay under 4 a second
// with a burst of 6. An ask past the bucket is dropped unanswered, counted and said once: it costs the host no trace and no line.
constexpr N::IntentBudget kAskBudget{6.f, 4.f};

struct Slot {
    uint64_t lastGrantMs = 0;            // 0: none yet
    uint64_t nextSayMs = 0;
    N::IntentBucket asks;
    N::IntentBucket answers;
    std::vector<ue_wrap::CachedObjRef> holes;   // the holes this sender's digs made
    bool shovelDirt = false;             // a shovel dig of this sender was granted since its last throw: its shovel holds dirt (mainPlayer.cpp:2430)
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

N::Session* g_session = nullptr;
uint32_t g_asks = 0, g_granted = 0, g_spawnFailed = 0, g_unmeasured = 0;
uint32_t g_refused[N::bury_reason::kCount] = {};
uint32_t g_answersHeld = 0, g_noWorld = 0, g_overBudget = 0, g_feedbackLost = 0;
bool g_overBudgetSaid = false, g_feedbackSaid = false;
size_t g_intervalLogged = 0;

const char* ReasonText(uint8_t r) {
    switch (r) {
    case N::bury_reason::kFar:    return "the place is past the sender's reach";
    case N::bury_reason::kFast:   return "the sender's last dig is too near in time";
    case N::bury_reason::kCap:    return "the sender's living holes are at their count";
    case N::bury_reason::kHand:   return "the sender's hand has not held the tool";
    case N::bury_reason::kGround: return "the ground at the place is not one the dig takes";
    default:                      return "?";
    }
}

// A refusal: counted, said once per sender per kSayMs, and answered (within the sender's answer budget).
void Refuse(uint8_t slot, uint32_t requestId, uint8_t reason) {
    ++g_refused[reason];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kSayMs;
        UE_LOGW("bury: slot %u's dig ask %u refused -- %s (#%u of this reason this session)", static_cast<unsigned>(slot), requestId,
                ReasonText(reason), g_refused[reason]);
    }
    if (!sl.answers.Take(kAnswerBudget, now)) {
        ++g_answersHeld;
        return;
    }
    N::BuryRefusedPayload p{};
    p.op = N::bury_answer_op::kRefused;
    p.requestId = requestId;
    p.reason = reason;
    g_session->SendReliableToSlot(slot, N::ReliableKind::BuryAnswer, &p, sizeof(p));
}

size_t LivingHoles(Slot& sl) {
    sl.holes.erase(std::remove_if(sl.holes.begin(), sl.holes.end(), [](const ue_wrap::CachedObjRef& r) { return !r.Alive(); }), sl.holes.end());
    return sl.holes.size();
}

// The dev row of the hostile drill's bury_dig arm: the host grants every ask, resolved once.
bool JudgeOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_judge_off);
    return s;
}

// The sender's puppet on the host, once it has taken a pose (before its first it stands at its spawn placeholder: no body), else null.
void* SenderPuppet(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return (rp && rp->valid() && rp->HasPose()) ? rp->GetActor() : nullptr;
}

// The forward vector of the sender's puppet: the digger's forward in the game's own dig. Zero when the puppet does not read (the engine's
// rotation of a zero forward is then what the hole takes; the granted path has already read the same puppet).
ue_wrap::FVector SenderForward(uint8_t slot) {
    void* const puppet = SenderPuppet(slot);
    return puppet ? ue_wrap::engine::GetActorForwardVector(puppet) : ue_wrap::FVector{};
}

// The place's distance from the sender's puppet, or a negative number when the puppet has no body to measure from.
float ReachDistance(uint8_t slot, const ue_wrap::FVector& at) {
    void* const puppet = SenderPuppet(slot);
    ue_wrap::FVector body{};
    if (!puppet || !ue_wrap::engine::TryGetActorLocation(puppet, body)) return -1.f;
    const float dx = at.X - body.X, dy = at.Y - body.Y, dz = at.Z - body.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The judge, in its order after the owed hand state: the reason of the first refusal, 0 when the ask passes (with the ground the host
// read, whose matType the hole takes).
uint8_t Judge(uint8_t slot, const N::BuryDigAskPayload& p, uint64_t now, H::GroundRead& ground) {
    Slot& sl = g_slots[slot];
    const wchar_t* const tool = p.cls == 1 ? kRakeClass : kShovelClass;
    if (!coop::hand_history::HeldWithin(slot, tool, coop::hand_carry::kHandLagMs, now)) return N::bury_reason::kHand;
    const ue_wrap::FVector at{p.place[0], p.place[1], p.place[2]};
    const float reach = ReachDistance(slot, at);
    if (reach < 0.f || reach > kReachUU) {   // out of reach, or no body to measure from: both are a place the host cannot place the sender at
        if (reach < 0.f) ++g_unmeasured;
        return N::bury_reason::kFar;
    }
    if (sl.lastGrantMs != 0 && now - sl.lastGrantMs < kMinGapMs) return N::bury_reason::kFast;
    if (LivingHoles(sl) >= kMaxHoles) return N::bury_reason::kCap;
    ground = H::GroundAt(at);
    const float dx = ground.point.X - at.X, dy = ground.point.Y - at.Y, dz = ground.point.Z - at.Z;
    if (ground.verdict != H::Ground::Takes || std::sqrt(dx * dx + dy * dy + dz * dz) > kGroundTolCm) return N::bury_reason::kGround;
    return 0;
}

}  // namespace

float SenderDistance(uint8_t slot, const ue_wrap::FVector& at) { return ReachDistance(slot, at); }

bool TakeShovelDirt(uint8_t slot) {
    bool& dirt = g_slots[slot].shovelDirt;
    const bool had = dirt;
    dirt = false;
    return had;
}

void Install(coop::net::Session* session) { g_session = session; }

void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask) {
    N::Session* const s = g_session;
    if (!s || !s->running() || s->role() != N::Role::Host || slot == 0 || slot >= coop::players::kMaxPeers) return;
    if (ask.op != N::bury_ask_op::kDig) return;
    const N::BuryDigAskPayload& p = ask.dig;
    ++g_asks;
    if (!s->IsSlotWorldReady(slot)) {   // a sender with no world digs nowhere: no answer, as it has no way to say one
        ++g_noWorld;
        return;
    }
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (!sl.asks.Take(kAskBudget, now)) {
        ++g_overBudget;
        if (!g_overBudgetSaid) {
            g_overBudgetSaid = true;
            UE_LOGW("bury: slot %u asks to dig faster than %.0f a second -- the asks past its budget are dropped unanswered (counted, said once)",
                    static_cast<unsigned>(slot), static_cast<double>(kAskBudget.perSecond));
        }
        return;
    }
    if (g_intervalLogged < kIntervalLogs) {   // the honest interval between a sender's digs
        ++g_intervalLogged;
        UE_LOGI("bury: slot %u's dig ask %u arrived %lld ms after its last granted dig (the pace bound is %llu ms)", static_cast<unsigned>(slot),
                p.requestId, sl.lastGrantMs ? static_cast<long long>(now - sl.lastGrantMs) : -1LL,
                static_cast<unsigned long long>(kMinGapMs));
    }
    // The hold the sender announced ahead of the ask is applied first, so the ask is judged against the hand it was sent from.
    coop::hand_item::ApplyOwedNow(*s, slot);
    H::GroundRead ground;
    if (JudgeOff()) {   // the red arm: every ask passes, and the hole stands where the ask said
        ground.matType = p.matType;
        ground.point = ue_wrap::FVector{p.place[0], p.place[1], p.place[2]};
    } else if (const uint8_t why = Judge(slot, p, now, ground)) {
        return Refuse(slot, p.requestId, why);
    }

    // Granted: the host makes the hole, and its BeginPlay reveals here. The reveal's own feedback (a rune's sound) is the sender's while
    // the feedback seams stand; before they do (the session's first seconds) the grant still runs and the feedback lands on the host,
    // counted and said once. The game's dig always spawns at scale 1, at its trace's hit, turned from the ground's normal and the digger's forward vector
    // (mainPlayer.cpp's dig notify, prop_rake.cpp's use): the host's own trace and the sender's puppet give the same two, and the ask's
    // place is only what the trace is judged against. MTA's server likewise derives what a client's action makes from its own state and
    // table (CGame.cpp:2529-2578, Packet_Bulletsync), never from the claim's own numbers.
    H::Hole h;
    h.cls = p.cls;
    h.at = ground.point;
    h.matType = ground.matType;
    if (!H::DigRotation(SenderForward(slot), ground.normal, h.rot)) {
        ++g_spawnFailed;
        UE_LOGE("bury: slot %u's dig ask %u was granted and the engine's MakeRotationFromAxes did not answer: no hole was made (class %d; "
                "counted)", static_cast<unsigned>(slot), p.requestId, p.cls);
        return;
    }
    std::optional<RF::Scope> feedback;
    if (RF::Ready()) {
        feedback.emplace(slot, p.requestId);
    } else {
        ++g_feedbackLost;
        if (!g_feedbackSaid) {
            g_feedbackSaid = true;
            UE_LOGW("bury: a dig was granted before the requester-feedback seams stand -- its reveal's sounds and hints land on the host "
                    "(counted, said once)");
        }
    }
    void* const hole = H::Spawn(h);
    feedback.reset();
    if (!hole) {
        ++g_spawnFailed;
        UE_LOGE("bury: slot %u's dig ask %u was granted and the host's hole could not be made (class %d; counted)", static_cast<unsigned>(slot),
                p.requestId, p.cls);
        return;
    }
    ++g_granted;
    sl.lastGrantMs = now;
    if (p.cls == 0) sl.shovelDirt = true;   // the game's dig loads the shovel with dirt after the hole; the rake's does not
    ue_wrap::CachedObjRef ref;
    ref.Set(hole);
    sl.holes.push_back(ref);
}

void OnDisconnect() {
    uint32_t refused = 0;
    for (const uint32_t n : g_refused) refused += n;
    if (g_asks != 0)
        UE_LOGI("bury: this session judged %u dig ask(s): %u granted, %u refused (far %u, fast %u, cap %u, hand %u, ground %u), %u held back from "
                "an answer, %u whose sender had no body, %u grants whose hole could not be made, %u from a sender with no world, %u dropped past "
                "the ask budget, %u granted before the feedback seams stood", g_asks, g_granted, refused,
                g_refused[N::bury_reason::kFar], g_refused[N::bury_reason::kFast], g_refused[N::bury_reason::kCap],
                g_refused[N::bury_reason::kHand], g_refused[N::bury_reason::kGround], g_answersHeld, g_unmeasured, g_spawnFailed, g_noWorld,
                g_overBudget, g_feedbackLost);
    g_asks = g_granted = g_spawnFailed = g_unmeasured = g_answersHeld = g_noWorld = g_overBudget = g_feedbackLost = 0;
    for (uint32_t& n : g_refused) n = 0;
    g_overBudgetSaid = g_feedbackSaid = false;
    g_intervalLogged = 0;
    g_session = nullptr;
}

}  // namespace coop::bury_dig_host
