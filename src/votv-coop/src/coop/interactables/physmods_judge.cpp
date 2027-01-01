// coop/interactables/physmods_judge.cpp -- see coop/interactables/physmods_judge.h. The queue is the plates' too
// (coop/player/body_ask_queue). Every ask gets one answer, as MTA answers each request
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3079-3112).

#include "coop/interactables/physmods_judge.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/interactables/physmods_panels.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/body_ask_queue.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_drive_host.h"  // ClientSyncerOf
#include "coop/props/prop_echo_suppress.h"  // MarkIncomingDestroy
#include "coop/props/prop_hold.h"
#include "coop/props/prop_syncer_host.h"  // AuthorsOrJustDid, kSyncerDistanceCm

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor

#include <cstring>

namespace coop::physmods_judge {
namespace {

namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::phys_mods;
namespace PS = coop::physmods_panels;
namespace N  = coop::net;
using Why = N::ModuleReason;

constexpr float kReachCm = 400.f;  // a client's ask, from its eye to the slot, and to the prop; a flight's, prop to slot
constexpr N::IntentBudget kAskBudget{4.f, 2.f};  // a sender's asks: four at once, two a second

using Queue = coop::BodyAskQueue<N::PhysModsStatePayload>;
using Ask = Queue::Ask;
Queue g_asks;
int g_making = 0;  // MakingModule's depth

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

bool SlotInReach(const ue_wrap::FVector& from, const PS::Panel& panel, int i) {
    ue_wrap::FVector at{};
    void* const component = panel.component(i);
    if (!component || !E::TryGetComponentLocation(component, at)) return false;
    const float dx = from.X - at.X, dy = from.Y - at.Y, dz = from.Z - at.Z;
    return dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
}

bool SeesSlot(int sender, const PS::Panel& panel, int i) {
    ue_wrap::FVector eye{};
    return EyeOf(sender, eye) && SlotInReach(eye, panel, i);
}

// Whether the prop and the slot are the sender's to bring together. A module in the flight the sender's own throw or
// kick gave it is measured where it flies, the host's copy at the last admitted row, and the sender may stand as far off
// as a syncer may (coop/props/container_break judges a syncer's own break so). Any other by what a player reaches.
bool InReach(const Ask& a, void* prop, const PS::Panel& panel, int i) {
    const auto sender = static_cast<uint8_t>(a.slot);
    const bool flies = coop::prop_syncer_host::AuthorsOrJustDid(a.p.eid, sender);
    ue_wrap::FVector at{};
    if (flies ? !E::TryGetActorLocation(prop, at) || !SlotInReach(at, panel, i) : !SeesSlot(a.slot, panel, i))
        return false;
    const float reach = flies ? coop::prop_syncer_host::kSyncerDistanceCm : kReachCm;
    return coop::element::IntentTarget::ForClientIntent(*PS::Session(), sender, reach).Authorize(prop).outcome ==
           coop::element::IntentOutcome::Ok;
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
    if (!InReach(a, prop, *panel, i)) return Why::OutOfReach;
    const uint8_t syncer = coop::prop_drive_host::ClientSyncerOf(a.p.eid);  // another client's flight is that client's
    if (coop::prop_hold::WhoHolds(prop, a.slot) != coop::prop_hold::Holder::None || (syncer && syncer != a.slot))
        return Why::Held;
    if (arr[i]) return Why::Filled;
    if (panel->hot()) return Why::Busy;
    uint8_t before[PS::kWireSlots];
    std::memcpy(before, arr, sizeof(arr));
    arr[i] = byte;
    if (!panel->write(arr)) return Why::Busy;
    panel->repaint(before, arr);
    static const bool s_keep = coop::config::ResolveFlag(coop::config_registry::rows::module_end_off);  // [dev] the red
    if (!s_keep) ue_wrap::component_calls::CallParamlessNamed(prop, L"K2_DestroyActor");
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
    static const bool s_none = coop::config::ResolveFlag(coop::config_registry::rows::module_make_off);  // [dev] the red
    void* const module = s_none ? nullptr : MakeAtBody(a.slot, a.p.byte);
    if (!module && !s_none) {
        panel->write(before);
        UE_LOGW("physmods: the module of byte=%u was not made -- slot=%u keeps it", a.p.byte, a.p.slot);
        return Why::Busy;
    }
    panel->repaint(before, arr);
    PS::PlaySlotSound(a.p.slot, false);
    PS::SendCanonical(-1, true);
    if (module)
        coop::hand_give::Give(static_cast<uint8_t>(a.slot), module, coop::hand_give::Into::Hand, &AnswerUnplug, a.p.slot);
    else
        AnswerUnplug(static_cast<uint8_t>(a.slot), 0, a.p.slot);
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

}  // namespace

MakingModule::MakingModule(bool on)
    : on_(on && !coop::config::ResolveFlag(coop::config_registry::rows::module_birth_touch)) {  // [dev] the red
    if (on_) ++g_making;
}
MakingModule::~MakingModule() { if (on_) --g_making; }
bool MakingModule::Active() { return g_making > 0; }

void OnAsk(int senderSlot, const N::PhysModsStatePayload& p) {
    if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const Queue::Pushed pushed = g_asks.Push(senderSlot, p, kAskBudget);
    if (pushed.taken) return;
    Answer(senderSlot, p.op, p.slot, Why::Rate, p.eid);  // the answer alone
    if (pushed.say) UE_LOGI("physmods: HOST slot %d asks faster than it is answered", senderSlot);
}

void Tick() { g_asks.Drain(&Judge); }

void OnDisconnect() { g_asks.Clear(); }

}  // namespace coop::physmods_judge
