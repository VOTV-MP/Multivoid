// coop/interactables/laptop_power_intent.cpp -- see coop/interactables/laptop_power_intent.h.

#include "coop/interactables/laptop_power_intent.h"

#include "coop/config/config.h"  // [dev] the drill's red arm
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/interactables/device_occupancy.h"  // HolderOf: who holds the computer
#include "coop/interactables/laptop_power.h"      // the host's level, and the chain tracker
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"  // Deny: a refusal the asker could not foresee is heard
#include "coop/session/net_pump.h"      // IsInAnnouncedWorld: a client's own world load runs natively

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/appliance.h"  // CallAction: a player's interaction dispatch
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstring>

namespace coop::laptop_power_intent {
namespace {

namespace L  = ue_wrap::laptop;
namespace LP = coop::laptop_power;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowPress, "laptop_power_intent", L"laptop_C", L"actionOptionIndex", Declared);
constexpr int kTagPress = 0x4C504930;  // 'LPI0'

// A player's use reaches as far as the look-at trace, 200 by default. Twice that is the reach, as the camera's and
// the power panel's; the authority adds the computer's own bounds and its allowance for a lagging pose.
constexpr float kReachUU = 400.0f;

constexpr coop::net::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t   kQueueCap     = 8;
constexpr uint64_t kRefusalSayMs = 10000;  // a sender's refusals, said once in this long
constexpr uint64_t kClientSayMs  = 60000;  // a client's refused presses, said once in this long

std::atomic<coop::net::Session*> g_session{nullptr};
bool   g_tried = false;
Counts g_counts;

uint64_t g_nextSayMs = 0;  // CLIENT: the refused presses' line
uint64_t g_sinceSaid = 0;
bool     g_saidAutoPress = false;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// ---- host side -------------------------------------------------------------------------------
// One sender: its queued requests with their bucket, and the latches that clear with its occupant.
struct Slot {
    coop::net::IntentQueue<coop::net::LaptopPowerIntentPayload> queue;
    uint64_t nextSayMs = 0;
    bool     waitSaid  = false;  // a wait for the body, said once a streak
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A refusal, already counted: said for a sender once in kRefusalSayMs.
void SayHostRefusal(uint8_t slot, const char* why) {
    const uint64_t now = NowMs();
    if (now < g_slots[slot].nextSayMs) return;
    g_slots[slot].nextSayMs = now + kRefusalSayMs;
    const Counts& c = g_counts;
    UE_LOGI("[LAPTOP-INTENT] refused slot %u's press: %s (%llu refused this session)", static_cast<unsigned>(slot),
            why, static_cast<unsigned long long>(c.badValue + c.queueFull + c.claimed + c.outOfReach + c.noComputer +
                                                 c.noChain));
}

// False keeps the request at its sender's queue head: the host has no body for the sender yet, so its reach cannot be
// measured. Everything else is run or answered, and consumed.
bool Execute(coop::net::Session& s, uint8_t desired, uint8_t slot) {
    void* const computer = L::EnsureResolved() ? L::Instance() : nullptr;
    if (!computer || !LP::Watching()) {
        ++g_counts.noComputer;
        SayHostRefusal(slot, "there is no computer here, or its chain is not followed");
        return true;
    }
    const uint8_t holder = coop::device_occupancy::HolderOf(L"laptop");
    if (holder != 0xFF && holder != slot) {
        ++g_counts.claimed;
        LP::SendLevelTo(s, slot);
        coop::requester_feedback::Deny(s, slot);
        SayHostRefusal(slot, "another player holds the computer");
        return true;
    }
    const coop::element::IntentSubject subject =
        coop::element::IntentTarget::ForClientIntent(s, slot, kReachUU).Authorize(computer);
    if (subject.outcome == coop::element::IntentOutcome::NoBody) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("[LAPTOP-INTENT] slot %u's presses wait: the host has no body for it yet",
                    static_cast<unsigned>(slot));
        }
        return false;
    }
    if (!subject) {
        ++g_counts.outOfReach;
        LP::SendLevelTo(s, slot);
        coop::requester_feedback::Deny(s, slot);
        SayHostRefusal(slot, coop::element::OutcomeName(subject.outcome));
        return true;
    }
    const LP::View v = LP::Read();
    if (v.level.chain != 0 || v.level.target == desired) {
        ++g_counts.unchanged;
        LP::SendLevelTo(s, slot);
        return true;
    }
    // The body Authorize just measured is the sender's puppet, passed as the player of the press.
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = (rp && rp->valid()) ? rp->GetActor() : nullptr;
    ue_wrap::appliance::CallAction(computer, body, LP::kPowerAction);
    // The chain the press started is the answer: the tracker saw it, and the level went to every client.
    if (LP::Read().counts.armed == v.counts.armed) {
        ++g_counts.noChain;
        LP::SendLevelTo(s, slot);
        SayHostRefusal(slot, "the computer's own press started no chain");
        return true;
    }
    ++g_counts.performed;
    UE_LOGI("[LAPTOP-INTENT] host pressed the computer for slot %u (to %u)", static_cast<unsigned>(slot),
            static_cast<unsigned>(desired));
    return true;
}

// ---- the client's gate -----------------------------------------------------------------------
// The refused presses, said once in kClientSayMs with the number that followed.
void SayClientRefusal(bool sent) {
    const uint64_t now = NowMs();
    if (now < g_nextSayMs) { ++g_sinceSaid; return; }
    UE_LOGI("[LAPTOP-INTENT] refused this client's own power press: %s (%llu more since the last line)",
            sent ? "sent to the host" : "its own chain is in flight, nothing sent",
            static_cast<unsigned long long>(g_sinceSaid));
    g_nextSayMs = now + kClientSayMs;
    g_sinceSaid = 0;
}

sg::Verdict OnPressPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Client || !call.object) return sg::Verdict::Run;
    static R::ParamOffset s_action{L"action"};
    const int32_t off = s_action.Of(call.function);
    if (off < 0 || *(call.locals + off) != LP::kPowerAction) return sg::Verdict::Run;
    // The lane's own press, a lane with no watch to follow by, and this client's own world load run natively.
    if (LP::Applying() || !LP::Watching() || !coop::net_pump::IsInAnnouncedWorld(call.object))
        return sg::Verdict::Run;
    // [dev] the drill's red: the client's own press runs and nothing is sent.
    static const bool s_redAsk = coop::config::ResolveEnum(::coop::config_registry::rows::laptop_power_red) == "ask";
    if (s_redAsk) return sg::Verdict::Run;
    L::PowerState power;
    if (!L::ReadPowerOf(call.object, power)) return sg::Verdict::Run;
    if (power.beginplayTurnOn == 1) {
        // The game's own press at BeginPlay is on for this computer: a press here may be that one, so none is sent.
        if (!g_saidAutoPress) {
            g_saidAutoPress = true;
            UE_LOGW("[LAPTOP-INTENT] this computer turns itself on at BeginPlay: a refused press is not sent");
        }
        return sg::Verdict::Cancel;
    }
    // Its settled value is not known while its own chain runs.
    if (LP::InFlight(call.object)) {
        SayClientRefusal(false);
        return sg::Verdict::Cancel;
    }
    coop::net::LaptopPowerIntentPayload p{};
    p.desired = power.isOpened ? 0 : 1;
    if (!s->SendReliable(coop::net::ReliableKind::LaptopPowerIntent, &p, sizeof(p))) {
        UE_LOGW("[LAPTOP-INTENT] the client's power press was not sent (the session refused it)");
        return sg::Verdict::Cancel;
    }
    ++g_counts.sent;
    SayClientRefusal(true);
    return sg::Verdict::Cancel;
}

}  // namespace

// The install pump calls this every tick; past the first call it is a store and one compare.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_tried) return;
    g_tried = true;
    if (sg::WatchName(kRowPress, kTagPress, &OnPressPre, nullptr) && sg::NameWatchLive(kRowPress, kTagPress))
        UE_LOGI("[LAPTOP-INTENT] the computer's power press gate is registered");
    else
        UE_LOGE("[LAPTOP-INTENT] the script-body gate refused the watch on the computer's press -- for the rest of "
                "this process a client's press runs only where it is made");
}

void Tick(coop::net::Session& session) {
    if (!session.running() || session.role() != coop::net::Role::Host) return;
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, NowMs, [&](const coop::net::LaptopPowerIntentPayload& p) {
            if (!Execute(session, p.desired, slot)) return coop::net::Served::Wait;  // a wait spends no token
            sl.waitSaid = false;
            return coop::net::Served::Done;
        });
    }
}

void OnReliable(coop::net::Session& session, const void* payload, size_t len, int senderSlot) {
    if (session.role() != coop::net::Role::Host || senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) {
        UE_LOGW("[LAPTOP-INTENT] a power press dropped (sender slot %d)", senderSlot);
        return;
    }
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    ++g_counts.asked;
    coop::net::LaptopPowerIntentPayload p{};
    const bool whole = len >= sizeof(p);
    if (whole) std::memcpy(&p, payload, sizeof(p));
    if (!whole || p.desired > 1) {
        ++g_counts.badValue;
        SayHostRefusal(slot, whole ? "a value past 1" : "a short message");
        return;
    }
    Slot& sl = g_slots[slot];
    if (!sl.queue.Push(std::move(p), kQueueCap)) {
        ++g_counts.queueFull;
        SayHostRefusal(slot, "its queue is full");
        return;
    }
    if (sl.queue.size() > g_counts.queueHigh) g_counts.queueHigh = sl.queue.size();
}

void OnDisconnect(coop::subsystems::DisconnectEdge) {
    const Counts& c = g_counts;
    if (c.asked || c.sent)
        UE_LOGI("[LAPTOP-INTENT] session end -- asked=%llu performed=%llu unchanged=%llu bad=%llu full=%llu "
                "claimed=%llu reach=%llu no computer=%llu no chain=%llu queue high=%llu sent=%llu",
                static_cast<unsigned long long>(c.asked), static_cast<unsigned long long>(c.performed),
                static_cast<unsigned long long>(c.unchanged), static_cast<unsigned long long>(c.badValue),
                static_cast<unsigned long long>(c.queueFull), static_cast<unsigned long long>(c.claimed),
                static_cast<unsigned long long>(c.outOfReach), static_cast<unsigned long long>(c.noComputer),
                static_cast<unsigned long long>(c.noChain), static_cast<unsigned long long>(c.queueHigh),
                static_cast<unsigned long long>(c.sent));
    g_counts = Counts{};
    g_nextSayMs = 0;
    g_sinceSaid = 0;
    g_saidAutoPress = false;
}

Counts CountsNow() { return g_counts; }

}  // namespace coop::laptop_power_intent
