// coop/creatures/kerfur_convert_host.cpp -- the HOST executor half of the kerfur conversion: a
// KerfurConvertRequest runs the real verb on the host's copy, and every conversion verb's return, the
// host's own or a request's, converges on the successor its bracket captured (BindFormActor ->
// KerfurConvert). The feature narrative lives in kerfur_convert.h; interfaces in kerfur_convert_host.h.

#include "coop/creatures/kerfur_convert_host.h"

#include "coop/creatures/kerfur_entity.h"
#include "coop/creatures/kerfur_form_assembler.h"
#include "coop/creatures/kerfur_inline_turn_on.h"  // kAction, the box's turn-on action
#include "coop/creatures/npc_sync.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/npc.h"
#include "coop/element/prop.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_lifecycle.h"
#include "coop/requester_feedback/requester_feedback.h"  // the scope of a verb the host runs for a client
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::kerfur_convert_host {
namespace {

namespace R  = ue_wrap::reflection;
namespace KE = coop::kerfur_entity;
namespace EL = coop::element;
namespace PT = coop::prop_element_tracker;

std::atomic<coop::net::Session*> g_session{nullptr};

// Resolved kerfur refs (pushed by kerfur_convert::Install: SetClasses once both classes resolve,
// SetVerbs at the success site; read-only on the game thread here).
void* g_kerfurNpcClass  = nullptr;
void* g_kerfurPropClass = nullptr;
int32_t g_killOff       = -1;
std::atomic<bool> g_ready{false};  // the request latch

// The request whose verb is running: its object, and the slot that asked. Set around the call, read
// at the verb's entry (RequestSlotFor). Verbs are synchronous on the game thread, so one pair does.
void* g_runningObject = nullptr;
int   g_runningSlot   = -1;

// A sender's requests wait in a bounded queue and run one head a tick at a bounded rate: a conversion spawns and
// destroys actors. A request that can never run is refused into the tally, and so is one past the cap. Per-slot
// state: a leaver's queue goes with its occupant.
constexpr coop::net::IntentBudget kBudget{2.0f, 1.0f};
constexpr size_t kMaxPending = 4;

struct Slot {
    coop::net::IntentQueue<coop::net::KerfurConvertPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
coop::net::RefusalTally g_tally{"kerfur_convert"};

// Instruments (the kerfur_flood drill reads them against a baseline), per sender.
coop::roster_ledger::PerSlotState<uint32_t> g_runs;
coop::roster_ledger::PerSlotState<uint32_t> g_refused;

// The pose the converge binds the new form at: its own, read whole. No pose of the old form's stands
// in for it, since the verb places the new form itself: the turn-on stands the NPC upright 50 cm above
// the prop's spawn point, keeping only its yaw, and the turn-off drops the prop at the NPC's transform
// or at (0,0,20000) in the flesh room.
bool NewFormPose(void* newForm, const char* what, EL::ElementId oldEid, ue_wrap::FVector& loc,
                 ue_wrap::FRotator& rot) {
    const bool locRead = ue_wrap::engine::TryGetActorLocation(newForm, loc);
    if (locRead && ue_wrap::engine::TryGetActorRotation(newForm, rot)) return true;
    UE_LOGW("kerfur_convert: %s eid=%u -- the new form's %s could not be read; the converge fails", what,
            static_cast<unsigned>(oldEid), locRead ? "rotation" : "location");
    return false;
}

// The most-derived dropKerfurProp declarer for this actor's class, a collar variant's override
// included: ProcessEvent runs exactly the UFunction passed, so this IS the virtual dispatch the BP's
// own by-name call would have done. The base declares it, so a kerfur always has one.
void* PickDropPropFn(void* cls) {
    return R::FindDispatchFunctionCached(cls, L"dropKerfurProp");
}

// The turn-on is the box's own press, actionOptionIndex at the turn-on action: each box decides in its own
// graph, which calls spawnKerfuro or spawns the creature itself, and Asmodena's first asks that the box
// burns. The graphs read the action alone, so the player and the hit stay zero.
bool PressTurnOn(void* box, void* cls) {
    void* fn = R::FindDispatchFunctionCached(cls, L"actionOptionIndex");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<uint8_t>(L"action", coop::kerfur_inline_turn_on::kAction) && ue_wrap::Call(box, f);
}

// The dead prop form's element, released without a broadcast (the actor is a map key only, never
// dereferenced). Its destroy seam, which fired inside the verb, drained it already; the converge owns
// the old form's release all the same, and a second drain is a no-op.
void ReleaseHostPropSilent(void* deadActor, R::SlotId slot) {
    if (!deadActor) return;
    PT::UnmarkProcessedInit(deadActor, slot);
    PT::UnmarkKnownKeyedProp(deadActor, slot);
}

// A turn-on whose converge fails after the prop's destroy seam held its death back, the successor
// being captured: the death reaches the peers here instead, by eid, and the kerfur's record goes.
void RetirePropFormAsDeath(void* deadActor, R::SlotId slot, EL::ElementId eid) {
    ReleaseHostPropSilent(deadActor, slot);
    if (eid != EL::kInvalidId) {
        auto* s = g_session.load(std::memory_order_acquire);
        if (s && s->connected()) {
            coop::net::PropDestroyPayload dp{};
            dp.key.len = 0;
            dp.elementId = static_cast<uint32_t>(eid);
            s->SendPropDestroy(dp);
        }
    }
    KE::ReleaseKerfurForEid(eid);
}

// The turn-off's converge: the NPC is gone, and `newProp` is the prop the verb made, or null.
void ConvergeTurnOff(void* oldActor, EL::ElementId oldEid, void* newProp, const char* who) {
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    const EL::ElementId newEid = (newProp && NewFormPose(newProp, "turn_off", oldEid, loc, rot))
                                     ? coop::prop_lifecycle::RegisterHostPropSilent(newProp)
                                     : EL::kInvalidId;
    if (newEid == EL::kInvalidId) {
        // No successor, or none that binds: the kerfur is gone, not converted. The NPC died inside the
        // verb, which no destroy relay saw, so its death is relayed here.
        UE_LOGW("kerfur_convert: turn_off eid=%u (%s) -- %s; the NPC is retired as a plain death",
                static_cast<unsigned>(oldEid), who,
                newProp ? "the new prop could not be bound" : "the verb captured no successor");
        coop::npc_sync::SyncDestroyedNpcByEid(oldEid, oldActor);
        return;
    }
    coop::npc_sync::ReleaseNpcElementSilent(oldEid);
    KE::BindFormActor(oldEid, newProp, R::SlotIndexOf(newProp), newEid, KE::Form::Prop,
                      R::ClassNameOf(newProp), loc.X, loc.Y, loc.Z, rot.Pitch, rot.Yaw, rot.Roll);
    UE_LOGI("kerfur_convert: turn_off eid=%u (%s) converged at the verb's return -> prop %p eid=%u",
            static_cast<unsigned>(oldEid), who, newProp, static_cast<unsigned>(newEid));
}

// The turn-on's converge: the prop is gone, and `newNpc` is the NPC the verb made, or null.
void ConvergeTurnOn(void* oldActor, R::SlotId oldSlot, EL::ElementId oldEid, void* newNpc, const char* who) {
    if (!newNpc) {
        // No successor: the prop's death rode the generic relay (its seam holds back only for a
        // captured successor), and its record goes with it.
        UE_LOGW("kerfur_convert: turn-on eid=%u (%s) -- the verb captured no successor; the prop's death "
                "was relayed as a plain one", static_cast<unsigned>(oldEid), who);
        ReleaseHostPropSilent(oldActor, oldSlot);
        KE::ReleaseKerfurForEid(oldEid);
        return;
    }
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    const std::wstring cls = R::ClassNameOf(newNpc);
    const EL::ElementId newEid = NewFormPose(newNpc, "turn-on", oldEid, loc, rot)
                                     ? coop::npc_sync::RegisterHostNpcSilent(newNpc, cls)
                                     : EL::kInvalidId;
    if (newEid == EL::kInvalidId) {
        UE_LOGW("kerfur_convert: turn-on eid=%u (%s) -- the new NPC %p could not be bound; the prop's death is "
                "relayed on its own", static_cast<unsigned>(oldEid), who, newNpc);
        RetirePropFormAsDeath(oldActor, oldSlot, oldEid);
        return;
    }
    ReleaseHostPropSilent(oldActor, oldSlot);
    KE::BindFormActor(oldEid, newNpc, R::SlotIndexOf(newNpc), newEid, KE::Form::Npc, cls,
                      loc.X, loc.Y, loc.Z, rot.Pitch, rot.Yaw, rot.Roll);
    UE_LOGI("kerfur_convert: turn-on eid=%u (%s) converged at the verb's return -> NPC %p eid=%u",
            static_cast<unsigned>(oldEid), who, newNpc, static_cast<unsigned>(newEid));
}

}  // namespace

int RequestSlotFor(void* object) {
    return (object && object == g_runningObject) ? g_runningSlot : -1;
}

void ConvergeAtReturn(void* oldActor, R::SlotId oldIdx, EL::ElementId oldEid, bool toProp, int requestSlot) {
    char who[32];
    if (requestSlot >= 0) std::snprintf(who, sizeof(who), "slot %d's request", requestSlot);
    else std::snprintf(who, sizeof(who), "the host's own");
    if (oldActor && R::IsLiveAt(oldActor, oldIdx)) {
        // The verb returned with its kerfur standing: the game refused (a sentient kerfur) or failed to
        // spawn. Nothing converted, and no peer converted either: a client never runs the verb. MTA
        // answers a refused vehicle request (Server CGame.cpp:3042, VEHICLE_ATTEMPT_FAILED) because its
        // client holds an entering state to reset (Client CPacketHandler.cpp:2135); a client here holds
        // none once its gate refused, so a refusal sends nothing.
        UE_LOGI("kerfur_convert: %s eid=%u (%s) refused by the game -- nothing converted",
                toProp ? "turn_off" : "turn-on", static_cast<unsigned>(oldEid), who);
        return;
    }
    // The old form is gone: the successor the verb's bracket captured is the new form. An old form
    // with no element id (a kerfur never enrolled) converges the same way: the bind mints its kerfur
    // id, and the successor, whose generic spawn its capture held back, reaches the peers by it.
    const auto cap = coop::kerfur_form_assembler::ConsumeCapturedForm(/*wantNpc=*/!toProp);
    if (toProp) ConvergeTurnOff(oldActor, oldEid, cap.actor, who);
    else ConvergeTurnOn(oldActor, oldIdx, oldEid, cap.actor, who);
}

namespace {

// A refusal at the serve, said through the tally. It is not in RefusedFor: the request entered RunRequest, so it is
// a run, and each request is a run or a refusal, never both, which is what the drill's accounting holds.
void RefuseAtServe(uint8_t slot, const char* why) {
    g_tally.Note(slot, why, coop::net::RefusalTally::Clock::now());
}

// One queued request, at its serve: the checks of the world as it is now, then the real verb on the host's copy.
// Game thread: the verb's dispatches, its gate watch's return included, run inside this call.
void RunRequest(const coop::net::KerfurConvertPayload& payload, uint8_t senderPeerSlot) {
    ++g_runs[senderPeerSlot];
    const auto eid = static_cast<EL::ElementId>(payload.elementId);
    const char* what = payload.toProp ? "turn_off" : "turn-on";
    EL::Element* el = payload.toProp
        ? static_cast<EL::Element*>(EL::MirrorManager<EL::Npc>::Instance().Get(eid))
        : static_cast<EL::Element*>(EL::MirrorManager<EL::Prop>::Instance().Get(eid));
    void* actor = el ? el->GetActor() : nullptr;
    if (!actor || !el->HoldsLive(actor)) {
        RefuseAtServe(senderPeerSlot, "no live kerfur of that form (converted or stale)");
        return;
    }
    void* cls = R::ClassOf(actor);
    void* base = payload.toProp ? g_kerfurNpcClass : g_kerfurPropClass;
    if (!cls || !R::IsDescendantOfAny(cls, &base, 1)) {
        RefuseAtServe(senderPeerSlot, "targets no kerfur of that form");
        return;
    }
    // The BP's own guard before dropKerfurProp (actionName: `if (kill) return;`), replicated byte-exactly
    // from the disassembly, since the request calls the verb directly.
    if (payload.toProp && g_killOff >= 0 &&
        *(reinterpret_cast<const bool*>(reinterpret_cast<const uint8_t*>(actor) + g_killOff))) {
        RefuseAtServe(senderPeerSlot, "kill mode (SP parity)");
        return;
    }
    if (coop::requester_feedback::Refused()) {  // no scope can stand: the verb would show its feedback on the host
        RefuseAtServe(senderPeerSlot, "requester_feedback's seams are refused");
        return;
    }
    UE_LOGI("kerfur_convert: HOST running %s eid=%u for slot %u's request", what, payload.elementId, senderPeerSlot);
    // The verb's hints and sounds are the asker's.
    const coop::requester_feedback::Scope feedback(senderPeerSlot, 0);
    g_runningObject = actor;
    g_runningSlot = senderPeerSlot;
    if (payload.toProp) {
        uint8_t frame[16] = {};  // dropKerfurProp takes no params (install-guarded); a zeroed frame for safety
        R::CallFunction(actor, PickDropPropFn(cls), frame);
    } else if (!PressTurnOn(actor, cls)) {
        UE_LOGW("kerfur_convert: turn-on eid=%u -- the box's press could not be called", payload.elementId);
    }
    g_runningObject = nullptr;
    g_runningSlot = -1;
}

// One refusal into the tally, and into the sender's count when the slot is a client's (1 and up).
void Refuse(uint8_t slot, const char* why) {
    if (slot >= 1 && slot < coop::net::kMaxPeers) ++g_refused[slot];
    g_tally.Note(slot, why, coop::net::RefusalTally::Clock::now());
}

}  // namespace

void OnConvertRequest(const coop::net::KerfurConvertPayload& payload, uint8_t senderPeerSlot) {
    // Host-only (gated by the event_dispatch_intent router). Game thread (the event_feed drain). The request is
    // checked for what cannot change while it waits, then queued; Tick serves it.
    // Slot 0 is the host, whose own requests never arrive over the wire.
    if (senderPeerSlot == 0 || senderPeerSlot >= coop::net::kMaxPeers) {
        Refuse(senderPeerSlot, "unknown sender");
        return;
    }
    if (!g_ready.load(std::memory_order_acquire)) {
        Refuse(senderPeerSlot, "before install resolved");
        return;
    }
    // Every legitimate target is a host-range element (host props and NPCs are AllocHostId'd); an
    // out-of-range id is a spoof or a bug.
    if (!EL::Registry::IsAllowedHostAllocatedEid(static_cast<EL::ElementId>(payload.elementId))) {
        Refuse(senderPeerSlot, "outside the host range");
        return;
    }
    coop::net::KerfurConvertPayload copy = payload;
    if (!g_slots[senderPeerSlot].queue.Push(std::move(copy), kMaxPending)) Refuse(senderPeerSlot, "queue full");
}

void NoteRefused(uint8_t senderPeerSlot, const char* why) { Refuse(senderPeerSlot, why); }

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        g_slots[slot].queue.Serve(kBudget, coop::net::NowMs, [&](const coop::net::KerfurConvertPayload& p) {
            // A run's feedback goes to the asker: the head waits for those seams, or runs into the refusal when
            // they never will stand.
            if (!coop::requester_feedback::Ready() && !coop::requester_feedback::Refused())
                return coop::net::Served::Wait;
            RunRequest(p, slot);
            return coop::net::Served::Done;
        });
    }
    g_tally.Flush(coop::net::RefusalTally::Clock::now());
}

uint32_t RunsFor(int slot) { return slot >= 1 && slot < coop::net::kMaxPeers ? g_runs[slot] : 0; }
uint32_t RefusedFor(int slot) { return slot >= 1 && slot < coop::net::kMaxPeers ? g_refused[slot] : 0; }

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void SetClasses(void* npcClass, void* propClass) {
    g_kerfurNpcClass  = npcClass;
    g_kerfurPropClass = propClass;
}

void SetVerbs(int32_t killOff) {
    g_killOff = killOff;
    g_ready.store(true, std::memory_order_release);
}

void OnDisconnect() {
    g_runningObject = nullptr;
    g_runningSlot = -1;
    g_tally.Clear();
}

}  // namespace coop::kerfur_convert_host
