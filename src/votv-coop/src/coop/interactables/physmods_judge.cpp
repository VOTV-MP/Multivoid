// coop/interactables/physmods_judge.cpp -- see coop/interactables/physmods_judge.h. The queue, its budget and its
// wait for a sender's body are the cover lane's shape (coop/world/cover_judge). Every ask gets one answer, as MTA
// answers each request (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3079-3112).

#include "coop/interactables/physmods_judge.h"

#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_shared.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_echo_suppress.h"  // MarkIncomingDestroy
#include "coop/props/prop_hold.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor

#include <chrono>
#include <cstring>
#include <vector>

namespace coop::physmods_judge {
namespace {

namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::phys_mods;
namespace PS = coop::physmods_sync;
namespace N  = coop::net;
using Why = N::ModuleReason;

constexpr float    kReachCm = 400.f;   // a client's ask, from its eye to the slot, and to the prop
constexpr uint64_t kBodyWaitMs = 5000;  // an ask waits this long for its sender's body here
constexpr size_t   kAskQueueMax = 64;   // asks waiting, over all senders
constexpr N::IntentBudget kAskBudget{4.f, 2.f};  // a sender's asks: four at once, two a second
constexpr uint64_t kRateSayMs = 10000;  // a sender past it is logged once in this

struct Ask {
    int slot;  // the sender's
    N::PhysModsStatePayload p;
    uint64_t since;
};
std::vector<Ask> g_asks;
coop::roster_ledger::PerSlotState<N::IntentBucket> g_bucket;
coop::roster_ledger::PerSlotState<uint64_t> g_nextRateSayMs;
int g_making = 0;  // MakingModule's depth

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The answer echoes what the ask named: its op, its slot, and `eid`.
void Answer(int sender, uint8_t op, uint8_t slot, Why why, uint32_t eid) {
    N::PhysModsStatePayload p{};
    p.op = static_cast<uint8_t>(N::ModulesOp::Answer);
    p.slot = slot;
    p.byte = op;
    p.reason = static_cast<uint8_t>(why);
    p.eid = eid;
    if (auto* s = PS::Session()) s->SendReliableToSlot(sender, N::ReliableKind::PhysModsState, &p, sizeof(p));
}

bool EyeOf(int sender, ue_wrap::FVector& eye) {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(sender);
    return rp.valid() && rp.TryGetEyePosition(eye);
}

bool SeesSlot(int sender, const PS::Panel& panel, int i) {
    ue_wrap::FVector eye{}, at{};
    void* const component = panel.component(i);
    if (!component || !EyeOf(sender, eye) || !E::TryGetComponentLocation(component, at)) return false;
    const float dx = eye.X - at.X, dy = eye.Y - at.Y, dz = eye.Z - at.Z;
    return dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
}

// All reads first; then the slot is filled and the prop ended in one step. The type is read from the prop.
Why JudgePlug(const Ask& a) {
    const PS::Panel* const panel = PS::PanelAt(a.p.slot);
    if (!panel) return Why::Gone;
    uint8_t arr[PS::kWireSlots] = {};
    if (!panel->read(arr)) return Why::Busy;
    const int i = a.p.slot - panel->first;
    void* const prop = coop::element::LivePropActor(static_cast<coop::element::ElementId>(a.p.eid));
    const uint8_t byte = PM::ModuleByte(prop);
    if (!byte || !panel->takes(byte)) return Why::Gone;
    if (!SeesSlot(a.slot, *panel, i) ||
        coop::element::IntentTarget::ForClientIntent(*PS::Session(), static_cast<uint8_t>(a.slot), kReachCm)
                .Authorize(prop).outcome != coop::element::IntentOutcome::Ok)
        return Why::OutOfReach;
    if (coop::prop_hold::WhoHolds(prop, a.slot) != coop::prop_hold::Holder::None) return Why::Held;
    if (arr[i]) return Why::Filled;
    if (panel->hot()) return Why::Busy;
    uint8_t before[PS::kWireSlots];
    std::memcpy(before, arr, sizeof(arr));
    arr[i] = byte;
    if (!panel->write(arr)) return Why::Busy;
    panel->repaint(before, arr);
    ue_wrap::component_calls::CallParamlessNamed(prop, L"K2_DestroyActor");
    PS::PlaySlotSound(a.p.slot, true);
    PS::SendCanonical(-1, true);
    Answer(a.slot, a.p.op, a.p.slot, Why::Ok, a.p.eid);
    return Why::Ok;
}

// The slot's module made at the sender's body, as the game's unplug makes it at the player's.
void* MakeAtBody(int sender, uint8_t byte) {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(sender);
    void* const body = rp.valid() ? rp.GetActor() : nullptr;
    void* const cls = PM::ClassForByte(byte);
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!body || !cls || !E::TryGetActorLocation(body, at) || !E::TryGetActorRotation(body, rot)) return nullptr;
    const MakingModule making(true);
    void* const module = E::BeginDeferredSpawn(cls, at, rot);
    if (!module || E::FinishDeferredSpawn(module, at, rot)) return module;
    // Half made, it is one module too many: destroyed, and silently, since no peer was told of it.
    coop::prop_echo_suppress::MarkIncomingDestroy(module);
    E::DestroyActor(module);
    return nullptr;
}

// Sent by hand_give just before the module's HandGive: `eid` 0 when no give will go, so no ask is left open.
void AnswerUnplug(uint8_t sender, uint32_t eid, uint32_t slot) {
    Answer(sender, static_cast<uint8_t>(N::ModulesOp::UnplugAsk), static_cast<uint8_t>(slot), Why::Ok, eid);
}

Why JudgeUnplug(const Ask& a) {
    const PS::Panel* const panel = PS::PanelAt(a.p.slot);
    if (!panel) return Why::Gone;
    uint8_t arr[PS::kWireSlots] = {};
    if (!panel->read(arr)) return Why::Busy;
    const int i = a.p.slot - panel->first;
    if (!SeesSlot(a.slot, *panel, i)) return Why::OutOfReach;
    if (!a.p.byte || arr[i] != a.p.byte) return Why::Gone;
    if (panel->hot()) return Why::Busy;
    uint8_t before[PS::kWireSlots];
    std::memcpy(before, arr, sizeof(arr));
    arr[i] = 0;
    if (!panel->write(arr)) return Why::Busy;
    void* const module = MakeAtBody(a.slot, a.p.byte);
    if (!module) {
        panel->write(before);
        UE_LOGW("physmods: the module of byte=%u was not made -- slot=%u keeps it", a.p.byte, a.p.slot);
        return Why::Busy;
    }
    panel->repaint(before, arr);
    PS::PlaySlotSound(a.p.slot, false);
    PS::SendCanonical(-1, true);
    coop::hand_give::Give(static_cast<uint8_t>(a.slot), module, coop::hand_give::Into::Hand, &AnswerUnplug, a.p.slot);
    return Why::Ok;
}

void Judge(const Ask& a) {
    const bool plug = a.p.op == static_cast<uint8_t>(N::ModulesOp::PlugAsk);
    const Why why = plug ? JudgePlug(a) : JudgeUnplug(a);
    if (why != Why::Ok) {  // a refusal: the slots as they stand, then the answer
        PS::SendCanonical(a.slot, false);
        Answer(a.slot, a.p.op, a.p.slot, why, a.p.eid);
    }
    UE_LOGI("physmods: HOST slot %d asks to %hs slot=%u (eid=%u byte=%u): reason=%u", a.slot, plug ? "plug" : "unplug",
            a.p.slot, a.p.eid, a.p.byte, static_cast<unsigned>(why));
}

// The queued asks of a slot that left or was replaced are not judged for its successor.
void OnSlotReplaced(int slot, const coop::roster_ledger::Row&, const coop::roster_ledger::Row&) {
    for (size_t i = 0; i < g_asks.size();) {
        if (g_asks[i].slot == slot) g_asks.erase(g_asks.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
}

}  // namespace

MakingModule::MakingModule(bool on) : on_(on) { if (on_) ++g_making; }
MakingModule::~MakingModule() { if (on_) --g_making; }
bool MakingModule::Active() { return g_making > 0; }

void Install() { coop::roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced); }

void OnAsk(int senderSlot, const N::PhysModsStatePayload& p) {
    if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint64_t now = NowMs();
    if (g_asks.size() >= kAskQueueMax || !g_bucket[senderSlot].Take(kAskBudget, now)) {
        Answer(senderSlot, p.op, p.slot, Why::Rate, p.eid);  // the answer alone
        if (now >= g_nextRateSayMs[senderSlot]) {
            g_nextRateSayMs[senderSlot] = now + kRateSayMs;
            UE_LOGI("physmods: HOST slot %d asks faster than it is answered", senderSlot);
        }
        return;
    }
    g_asks.push_back({senderSlot, p, now});
}

void Tick() {
    if (g_asks.empty()) return;
    std::vector<Ask> asks;
    asks.swap(g_asks);
    for (const Ask& a : asks) {
        ue_wrap::FVector eye{};
        if (!EyeOf(a.slot, eye) && NowMs() - a.since < kBodyWaitMs) {  // a joiner's first pose follows its ready edge
            g_asks.push_back(a);
            continue;
        }
        Judge(a);
    }
}

void OnDisconnect() { g_asks.clear(); }

}  // namespace coop::physmods_judge
