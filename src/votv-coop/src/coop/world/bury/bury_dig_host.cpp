// coop/world/bury/bury_dig_host.cpp -- see coop/world/bury/bury_dig_host.h.

#include "coop/world/bury/bury_dig_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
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
#include <vector>

namespace coop::bury_dig_host {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace H  = ue_wrap::dirthole_hole;
namespace RF = coop::requester_feedback;

constexpr const wchar_t* kShovelClass = L"prop_shovel_C";
constexpr const wchar_t* kRakeClass = L"prop_rake_C";
// The dig's reach is mainPlayer.armLength's own order of magnitude and the sheet's number: 500 cm from the sender's puppet, to which the
// authority adds its pose pad.
constexpr float kReachUU = 500.f;
constexpr uint64_t kMinGapMs = 300;       // between one sender's granted digs
constexpr size_t kMaxHoles = 64;          // a sender's living holes
constexpr float kGroundTolCm = 50.f;      // how far the host's trace may meet the ground from the asked place
constexpr uint64_t kSayMs = 10000;        // a refusal is said once per sender per this
constexpr size_t kIntervalLogs = 32;      // the honest interval is logged for this many asks a session (M4)
constexpr N::IntentBudget kAnswerBudget{4.f, 2.f};   // a sender's answers: a flood of asks is answered a few a second

struct Slot {
    uint64_t lastGrantMs = 0;            // 0: none yet
    uint64_t nextSayMs = 0;
    N::IntentBucket answers;
    std::vector<ue_wrap::CachedObjRef> holes;   // the holes this sender's digs made
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

N::Session* g_session = nullptr;
uint32_t g_asks = 0, g_granted = 0, g_spawnFailed = 0, g_unmeasured = 0;
uint32_t g_refused[N::bury_reason::kCount] = {};
uint32_t g_answersHeld = 0;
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

// The forward vector of the sender's puppet on the host: the digger's forward in the game's own dig. Zero when the puppet does not read
// (the rotation then comes from the normal alone).
ue_wrap::FVector SenderForward(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = (rp && rp->valid()) ? rp->GetActor() : nullptr;
    return puppet ? ue_wrap::engine::GetActorForwardVector(puppet) : ue_wrap::FVector{};
}

// The judge, in its order after the owed hand state: the reason of the first refusal, 0 when the ask passes (with the ground the host
// read, whose matType the hole takes).
uint8_t Judge(N::Session& s, uint8_t slot, const N::BuryDigAskPayload& p, uint64_t now, H::GroundRead& ground) {
    Slot& sl = g_slots[slot];
    const wchar_t* const tool = p.cls == 1 ? kRakeClass : kShovelClass;
    if (!coop::hand_history::HeldWithin(slot, tool, coop::hand_carry::kHandLagMs, now)) return N::bury_reason::kHand;
    const ue_wrap::FVector at{p.place[0], p.place[1], p.place[2]};
    const EL::IntentSubject reach = EL::IntentTarget::ForClientIntent(s, slot, kReachUU).AuthorizeSegment(at, at);
    if (!reach) {   // out of reach, or no body to measure from: both are a place the host cannot place the sender at
        if (reach.outcome == EL::IntentOutcome::NoBody) ++g_unmeasured;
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

void Install(coop::net::Session* session) { g_session = session; }

void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask) {
    N::Session* const s = g_session;
    if (!s || !s->running() || s->role() != N::Role::Host || slot == 0 || slot >= coop::players::kMaxPeers) return;
    if (ask.op != N::bury_ask_op::kDig) return;
    const N::BuryDigAskPayload& p = ask.dig;
    ++g_asks;
    if (!s->IsSlotWorldReady(slot)) return;   // a sender with no world digs nowhere: no answer, as it has no way to say one
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (g_intervalLogged < kIntervalLogs) {   // the honest interval between a sender's digs (M4)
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
    } else if (const uint8_t why = Judge(*s, slot, p, now, ground)) {
        return Refuse(slot, p.requestId, why);
    }

    // Granted: the host makes the hole, and its BeginPlay reveals here. The reveal's own feedback (a rune's sound) is the sender's.
    // The game's dig always spawns at scale 1, at its trace's hit, turned from the ground's normal and the digger's forward vector
    // (mainPlayer.cpp's dig notify, prop_rake.cpp's use): the host's own trace and the sender's puppet give the same two, and the ask's
    // place is only what the trace is judged against. MTA's server likewise derives what a client's action makes from its own state and
    // table (CGame.cpp:2529-2578, Packet_Bulletsync), never from the claim's own numbers.
    H::Hole h;
    h.cls = p.cls;
    h.at = ground.point;
    h.rot = H::DigRotation(SenderForward(slot), ground.normal);
    h.matType = ground.matType;
    void* hole = nullptr;
    {
        RF::Scope feedback(slot, p.requestId);
        hole = H::Spawn(h);
    }
    if (!hole) {
        ++g_spawnFailed;
        UE_LOGE("bury: slot %u's dig ask %u was granted and the host's hole could not be made (class %d; counted)", static_cast<unsigned>(slot),
                p.requestId, p.cls);
        return;
    }
    ++g_granted;
    sl.lastGrantMs = now;
    ue_wrap::CachedObjRef ref;
    ref.Set(hole);
    sl.holes.push_back(ref);
}

void OnDisconnect() {
    uint32_t refused = 0;
    for (const uint32_t n : g_refused) refused += n;
    if (g_asks != 0)
        UE_LOGI("bury: this session judged %u dig ask(s): %u granted, %u refused (far %u, fast %u, cap %u, hand %u, ground %u), %u held back from "
                "an answer, %u whose sender had no body, %u grants whose hole could not be made", g_asks, g_granted, refused,
                g_refused[N::bury_reason::kFar], g_refused[N::bury_reason::kFast], g_refused[N::bury_reason::kCap],
                g_refused[N::bury_reason::kHand], g_refused[N::bury_reason::kGround], g_answersHeld, g_unmeasured, g_spawnFailed);
    g_asks = g_granted = g_spawnFailed = g_unmeasured = g_answersHeld = 0;
    for (uint32_t& n : g_refused) n = 0;
    g_intervalLogged = 0;
    g_session = nullptr;
}

}  // namespace coop::bury_dig_host
