// coop/interactables/laptop_parts_reset.cpp -- see coop/interactables/laptop_parts_reset.h.

#include "coop/interactables/laptop_parts_reset.h"

#include "coop/config/config.h"  // [dev] the drill's red arms
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/named_child.h"     // which parts are props of the session
#include "coop/props/prop_drive_host.h"  // Coast: a moved part streams until it rests; OverrideClientSyncer
#include "coop/session/net_pump.h"      // IsInAnnouncedWorld: a client's own world load runs natively

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::laptop_parts_reset {
namespace {

namespace L  = ue_wrap::laptop;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowReset, "laptop_parts_reset", L"laptop_C", L"setPcPartsDefaults", Declared);
constexpr int kTagReset = 0x4C505230;  // 'LPR0'

constexpr coop::net::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t   kQueueCap     = 8;
constexpr uint64_t kRefusalSayMs = 10000;  // a sender's refusals, said once in this long
constexpr uint64_t kClientSayMs  = 60000;  // a client's refused resets, said once in this long

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_tried = false;

struct Counts {
    // HOST
    uint64_t asked = 0, performed = 0, badValue = 0, queueFull = 0, notReady = 0, noComputer = 0, noCall = 0;
    // CLIENT
    uint64_t sent = 0;
};
Counts g_counts;

uint64_t g_nextSayMs = 0;  // CLIENT: the refused resets' line
uint64_t g_sinceSaid = 0;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// [dev] The drill's red arms, each resolved once.
bool Red(const char* arm) {
    static const std::string s = coop::config::ResolveString(::coop::config_registry::rows::pc_parts_red);
    return s == arm;
}

// ---- host side -------------------------------------------------------------------------------
// One sender: its queued requests with their bucket, and the latches that clear with its occupant.
struct Slot {
    coop::net::IntentQueue<coop::net::PcPartsResetIntentPayload> queue;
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
    UE_LOGI("[PARTS-RESET] refused slot %u's reset: %s (%llu refused this session)", static_cast<unsigned>(slot), why,
            static_cast<unsigned long long>(c.badValue + c.queueFull + c.notReady + c.noComputer + c.noCall));
}

// False keeps the request at its sender's queue head: the host has no body for the sender yet. Everything else is run
// or refused, and consumed.
bool Execute(coop::net::Session& s, uint8_t slot) {
    if (!s.IsSlotWorldReady(slot)) {
        ++g_counts.notReady;
        SayHostRefusal(slot, "its world is not ready");
        return true;
    }
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    if (!rp || !rp->valid()) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("[PARTS-RESET] slot %u's resets wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    void* const computer = L::EnsureResolved() ? L::Instance() : nullptr;
    if (!computer) {
        ++g_counts.noComputer;
        SayHostRefusal(slot, "there is no computer here");
        return true;
    }
    // The host's own function: the watch below coasts the parts it moved, as after the host's own press.
    if (!L::CallResetParts(computer)) {
        ++g_counts.noCall;
        SayHostRefusal(slot, "the computer's reset could not be run");
        return true;
    }
    ++g_counts.performed;
    UE_LOGI("[PARTS-RESET] host reset the computer's parts for slot %u", static_cast<unsigned>(slot));
    return true;
}

// The host's own run of the reset, whoever asked for it: every named part it moved streams until it rests.
void OnResetPost(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host || !call.object) return;
    if (Red("nocoast")) return;  // [dev] the host's reset is told to no one
    for (int i = 0; i < L::kPartCount; ++i) {
        void* const part = L::PartOf(call.object, i);
        if (part && !coop::named_child::Excluded(part))
            coop::prop_drive_host::Coast(part, "PC reset", coop::prop_drive_host::CoastCause::Verb);
    }
}

// ---- the client's gate -----------------------------------------------------------------------
// The refused resets, said once in kClientSayMs with the number that followed.
void SayClientRefusal() {
    const uint64_t now = NowMs();
    if (now < g_nextSayMs) { ++g_sinceSaid; return; }
    UE_LOGI("[PARTS-RESET] refused this client's own reset: sent to the host (%llu more since the last line)",
            static_cast<unsigned long long>(g_sinceSaid));
    g_nextSayMs = now + kClientSayMs;
    g_sinceSaid = 0;
}

// The host's own run is about to move the parts: one a client still syncs is the host's from here, ahead of the move. Taken
// back after it, the client's row ended on its own last pose, and a mouse just thrown went back to where it had landed.
void TakePartsBack(void* computer) {
    for (int i = 0; i < L::kPartCount; ++i)
        if (void* const part = L::PartOf(computer, i)) coop::prop_drive_host::OverrideClientSyncer(part, "PC reset");
}

sg::Verdict OnResetPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->running() && s->role() == coop::net::Role::Host && call.object) TakePartsBack(call.object);
    if (!s || !s->connected() || s->role() != coop::net::Role::Client || !call.object) return sg::Verdict::Run;
    // This client's own world load runs natively.
    if (!coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    if (Red("nointent")) return sg::Verdict::Run;  // [dev] the client's reset runs at home only
    coop::net::PcPartsResetIntentPayload p{};
    if (!s->SendReliable(coop::net::ReliableKind::PcPartsResetIntent, &p, sizeof(p))) {
        UE_LOGW("[PARTS-RESET] the client's reset was not sent (the session refused it)");
        return sg::Verdict::Cancel;
    }
    ++g_counts.sent;
    SayClientRefusal();
    return sg::Verdict::Cancel;
}

}  // namespace

// The install pump calls this every tick; past the first call it is a store and one compare.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_tried) return;
    g_tried = true;
    if (sg::WatchName(kRowReset, kTagReset, &OnResetPre, &OnResetPost) && sg::NameWatchLive(kRowReset, kTagReset))
        UE_LOGI("[PARTS-RESET] the computer's parts reset gate is registered");
    else
        UE_LOGE("[PARTS-RESET] the script-body gate refused the watch on the computer's parts reset -- for the rest of "
                "this process a reset moves the parts only where it is made");
}

void Tick(coop::net::Session& session) {
    if (!session.running() || session.role() != coop::net::Role::Host) return;
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, NowMs, [&](const coop::net::PcPartsResetIntentPayload&) {
            if (!Execute(session, slot)) return coop::net::Served::Wait;  // a wait spends no token
            sl.waitSaid = false;
            return coop::net::Served::Done;
        });
    }
}

void OnReliable(coop::net::Session& session, const void* payload, size_t len, int senderSlot) {
    if (session.role() != coop::net::Role::Host || senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) {
        UE_LOGW("[PARTS-RESET] a reset dropped (sender slot %d)", senderSlot);
        return;
    }
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    ++g_counts.asked;
    coop::net::PcPartsResetIntentPayload p{};
    const bool whole = len >= sizeof(p);
    if (whole) std::memcpy(&p, payload, sizeof(p));
    if (!whole || p.zero != 0) {
        ++g_counts.badValue;
        SayHostRefusal(slot, whole ? "a byte that is not zero" : "a short message");
        return;
    }
    if (!g_slots[slot].queue.Push(std::move(p), kQueueCap)) {
        ++g_counts.queueFull;
        SayHostRefusal(slot, "its queue is full");
    }
}

void OnDisconnect(coop::subsystems::DisconnectEdge) {
    const Counts& c = g_counts;
    if (c.asked || c.sent)
        UE_LOGI("[PARTS-RESET] session end -- asked=%llu performed=%llu bad=%llu full=%llu not ready=%llu "
                "no computer=%llu no call=%llu sent=%llu",
                static_cast<unsigned long long>(c.asked), static_cast<unsigned long long>(c.performed),
                static_cast<unsigned long long>(c.badValue), static_cast<unsigned long long>(c.queueFull),
                static_cast<unsigned long long>(c.notReady), static_cast<unsigned long long>(c.noComputer),
                static_cast<unsigned long long>(c.noCall), static_cast<unsigned long long>(c.sent));
    g_counts = Counts{};
    g_nextSayMs = 0;
    g_sinceSaid = 0;
}

}  // namespace coop::laptop_parts_reset
