// coop/world/bury/bury_throw_host.cpp -- see coop/world/bury/bury_throw_host.h.

#include "coop/world/bury/bury_throw_host.h"

#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_history.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/world/bury/bury_dig_host.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/shovel_dirt.h"

#include <cmath>

namespace coop::bury_throw_host {
namespace {

namespace N  = coop::net;
namespace SD = ue_wrap::shovel_dirt;

constexpr const wchar_t* kShovelClass = L"prop_shovel_C";
// The place the ball is spawned at: the game's own is the shovel component, within the player's arm of its body; 300 cm in total from the
// sender's puppet allows the host's copy of the sender to trail its body, as the dig's reach does (bury_dig_host).
constexpr float kPlaceReachUU = 300.f;
constexpr uint64_t kSayMs = 10000;   // a refusal is said once per sender per this
// A sender's throws: one needs a granted dig since the last, which the dig's own pace (300 ms) holds to 3.3 a second, so an honest
// client's asks, refused ones included, stay under 3 a second with a burst of 4; an answer budget as the dig's.
constexpr N::IntentBudget kAskBudget{4.f, 3.f};
constexpr N::IntentBudget kAnswerBudget{4.f, 2.f};

struct Slot {
    uint64_t nextSayMs = 0;
    N::IntentBucket asks;
    N::IntentBucket answers;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

N::Session* g_session = nullptr;
uint32_t g_asks = 0, g_granted = 0, g_noWorld = 0, g_overBudget = 0, g_spawnFailed = 0, g_noVelocity = 0;
uint32_t g_refused[N::bury_reason::kCount] = {};
uint32_t g_answersHeld = 0;
bool g_overBudgetSaid = false;
GrantHook g_grantHook = nullptr;

const char* ReasonText(uint8_t r) {
    switch (r) {
    case N::bury_reason::kFar:    return "the place is past the sender's reach";
    case N::bury_reason::kHand:   return "the sender's hand has not held the shovel";
    case N::bury_reason::kNoDirt: return "the sender's shovel holds no dirt the host granted";
    case N::bury_reason::kCannot: return "the host could not spawn the ball";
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
        UE_LOGW("bury: slot %u's throw ask %u refused -- %s (#%u of this reason this session)", static_cast<unsigned>(slot), requestId,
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

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask) {
    N::Session* const s = g_session;
    if (!s || !s->running() || s->role() != N::Role::Host || slot == 0 || slot >= coop::players::kMaxPeers) return;
    if (ask.op != N::bury_ask_op::kThrow) return;
    const N::BuryThrowAskPayload& p = ask.throwAsk;
    ++g_asks;
    if (!s->IsSlotWorldReady(slot)) {   // a sender with no world throws nothing: no answer, as it has no way to say one
        ++g_noWorld;
        return;
    }
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (!sl.asks.Take(kAskBudget, now)) {
        ++g_overBudget;
        if (!g_overBudgetSaid) {
            g_overBudgetSaid = true;
            UE_LOGW("bury: slot %u asks to throw faster than %.0f a second -- the asks past its budget are dropped unanswered (counted, said once)",
                    static_cast<unsigned>(slot), static_cast<double>(kAskBudget.perSecond));
        }
        return;
    }
    // The hold the sender announced ahead of the ask is applied first, so the ask is judged against the hand it was sent from.
    coop::hand_item::ApplyOwedNow(*s, slot);
    // The sender's game empties its shovel after every throw call, granted or not (mainPlayer.cpp:2385), so the host's word of the dirt
    // is spent by the ask itself.
    const bool dirt = coop::bury_dig_host::TakeShovelDirt(slot);
    const ue_wrap::FVector at{p.place[0], p.place[1], p.place[2]};
    if (!coop::hand_history::HeldWithin(slot, kShovelClass, coop::hand_carry::kHandLagMs, now)) return Refuse(slot, p.requestId, N::bury_reason::kHand);
    if (!dirt) return Refuse(slot, p.requestId, N::bury_reason::kNoDirt);
    const float reach = coop::bury_dig_host::SenderDistance(slot, at);
    if (reach < 0.f || reach > kPlaceReachUU) return Refuse(slot, p.requestId, N::bury_reason::kFar);

    // Granted: the ball is born by the three steps of mainPlayer_C::throwShovelItem (mainPlayer.cpp:17024-17048: begin at the shovel
    // component's world transform, finish, set the static mesh's linear velocity). The sender's puppet's own throwShovelItem is not
    // called: its wSubmesh is a first-person component the puppet never poses, so the transform it would spawn at is not the thrower's.
    const ue_wrap::FRotator rot{p.rot[0], p.rot[1], p.rot[2]};
    const ue_wrap::FVector vel{p.vel[0], p.vel[1], p.vel[2]};
    void* ball = nullptr;
    const SD::Spawn made = SD::SpawnDirtball(at, rot, vel, ball);
    if (made == SD::Spawn::NoClass || made == SD::Spawn::NoSpawn) {
        ++g_spawnFailed;
        UE_LOGE("bury: slot %u's throw ask %u was granted and the host's dirtball could not be made (%s; counted)", static_cast<unsigned>(slot),
                p.requestId, made == SD::Spawn::NoClass ? "prop_dirtball_C is not loaded here" : "the begin or the finish gave no actor");
        return Refuse(slot, p.requestId, N::bury_reason::kCannot);
    }
    if (made == SD::Spawn::NoMesh) {
        ++g_noVelocity;
        UE_LOGE("bury: slot %u's throw ask %u made the host's dirtball %p and its mesh took no velocity: the ball lies where it was born (counted)",
                static_cast<unsigned>(slot), p.requestId, ball);
    }
    // The ball is a garbage clump born of no pile, so the clump family (coop/props/clump_birth) takes its birth at the finish: at its next
    // drain, a tick later, it is enrolled and sent as a PropSpawn, and when it lands as a chip pile the trash seam moves its id onto the
    // pile, a PropConvert to every peer.
    ++g_granted;
    if (g_grantHook) g_grantHook(slot, p.requestId, ball, at, vel);
    UE_LOGI("bury: slot %u's throw ask %u granted: the host's dirtball %p at %.0f %.0f %.0f, %.0f cm from the sender, speed %.0f cm/s", static_cast<unsigned>(slot),
            p.requestId, ball, static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(reach),
            std::sqrt(static_cast<double>(vel.X) * vel.X + static_cast<double>(vel.Y) * vel.Y + static_cast<double>(vel.Z) * vel.Z));
}

void OnDisconnect() {
    uint32_t refused = 0;
    for (const uint32_t n : g_refused) refused += n;
    if (g_asks != 0)
        UE_LOGI("bury: this session judged %u throw ask(s): %u granted, %u refused (far %u, hand %u, nodirt %u, cannot %u), %u held back from an "
                "answer, %u from a sender with no world, %u dropped past the ask budget, %u granted whose ball took no velocity, %u grants whose "
                "ball could not be made", g_asks, g_granted, refused, g_refused[N::bury_reason::kFar], g_refused[N::bury_reason::kHand],
                g_refused[N::bury_reason::kNoDirt], g_refused[N::bury_reason::kCannot], g_answersHeld, g_noWorld, g_overBudget, g_noVelocity,
                g_spawnFailed);
    g_asks = g_granted = g_noWorld = g_overBudget = g_spawnFailed = g_noVelocity = g_answersHeld = 0;
    for (uint32_t& n : g_refused) n = 0;
    g_overBudgetSaid = false;
    g_session = nullptr;
}

void SetGrantHook(GrantHook hook) { g_grantHook = hook; }

}  // namespace coop::bury_throw_host
