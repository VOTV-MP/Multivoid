// coop/props/remote_prop_destroy.cpp -- the prop-destroy receiver path, one concept: apply a
// host PropDestroy to this peer. Resolve the doomed local actor (by eid, then key), drain its
// mirror, then the terminal teardown (clear any kinematic drive, release a local grab,
// echo-suppress, destroy). Includes the destroy-before-load deferred re-apply (TryApplyDestroy,
// driven by the quiescence-drain order owner) and the local-consume helpers. The cached
// destroy UFunction lives here, the destroy concept's own state; the convert path's
// echo-destroy routes through DestroyEchoSuppressed (remote_prop_internal.h), so that TU
// never touches it. ResolveLiveActorByEid stands in remote_prop_bind.cpp (the drive, release and
// convert paths share it). Game thread only (the event drain and the quiescence sweep); no
// mutex.

#include "coop/props/remote_prop.h"
#include "remote_prop_internal.h"  // impl-private (src-local), NOT under include/

#include "coop/config/config.h"                // the seams drill's red arm
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"            // GiveUp: a destroyed eid's held messages are dropped
#include "coop/props/bucket_sync.h"           // OnElementEnded: a bucket's state, a row waiting for its bind included
#include "coop/world/bury/bury_client.h"      // OnPropEnded: a grab mound parked for this prop
#include "coop/element/mirror_manager.h"
#include "coop/element/registry.h"             // Registry::EidForActor (the key fallback refuses another incarnation)
#include "coop/interactables/physmods_ask.h"   // OnTaken: a module's guard ends with the module
#include "coop/element/mirror_managers.h"     // PropMirrors() (UnregisterPropMirror)
#include "coop/net/refusal_tally.h"           // a guest's refused destroy of a base computer part
#include "coop/props/named_child.h"           // IsNamedKey: a part of the base computer
#include "coop/element/quiescence_drain.h"    // ArmPendingDestroy (destroy-before-load capture)
#include "coop/props/join_membership_sweep.h" // HasLoadTailQuiesced (steady-state vs load-tail gate for the defer)
#include "coop/creatures/kerfur_entity.h"     // ForgetKerfurPropMirror (mirror teardown), ReleaseKerfurForEid (EndJudged)
#include "coop/dev/guest_acts_red.h"          // [dev] the guest's acts drill's red arm
#include "ue_wrap/devices/drone.h"            // MarkSackTaken (EndingClientCopy)
#include "coop/voice/toy_voice_client.h"       // OnElementEnded: a repeater toy's voice entry
#include "coop/net/session.h"                  // SendReliable (EndJudged)
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"     // players::Registry::Get().Local() (TryApplyDestroy)
#include "coop/props/prop_echo_suppress.h"    // MarkIncomingDestroy
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"  // the key branch
#include "coop/props/trash_channel.h"         // ClearClientCarry (a destroyed carried clump)
#include "coop/props/trash_mirror.h"          // Retire (the trash teardown path)
#include "ue_wrap/engine/engine.h"                   // ReleaseMainPlayerGrabIfHolding
#include "ue_wrap/core/hot_path_guard.h"           // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/cached_obj_ref.h"
#include "coop/element/class_load_wait.h"      // Cancel: a parked spawn the destroy ends
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"                     // IsChipPile / IsGarbageClump
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"              // P::name::ActorClassName / DestroyActorFn

#include <algorithm>
#include <string>
#include <vector>

namespace coop::remote_prop {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;

namespace {

// Is `eid` currently rendered by a trash mirror -- a chip pile or a garbage clump this peer
// mirrors? Trash retires through trash_mirror::Retire, which releases the GC pin the mirror owns;
// destroying the actor by the keyed path below would leave it rooted.
bool IsTrashMirrorEid_(uint32_t eid) {
    void* a = ResolveLiveActorByEid(eid);
    return a && (ue_wrap::prop::IsChipPile(a) || ue_wrap::prop::IsGarbageClump(a));
}

// The lanes that hear a peer's destroy applied here; registered at their install, read on the game thread.
std::vector<DestroyHeardFn> g_destroyHeard;

// The consumers of the host's judged destroys (SubscribeJudgedDestroy); added once at install, game thread.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<JudgedDestroyFn> g_judgedSubs;
ElementBoundFn g_elementBound = nullptr;   // SetElementListener's pair
ElementEndedFn g_elementEnded = nullptr;

// The dev drills' watch on the PropDestroy messages that reach OnDestroy: one sender slot and up to
// two eids, each counted on its own, so the receive path allocates nothing and truncates nothing.
// Each eid also carries the key of its actor at arm time (empty when none), for a destroy sent by key
// alone. Set through WatchWireDestroys, read through WireDestroysNaming.
struct WireWatch {
    int slot = -1;
    coop::element::ElementId a = coop::element::kInvalidId, b = coop::element::kInvalidId;
    std::wstring keyA, keyB;
    uint32_t countA = 0, countB = 0;
};
WireWatch g_wireWatch;

// The key of the live actor an eid names, as the wire carries it (at most 31 chars); empty when the eid
// has no live actor or its actor has no key.
std::wstring WatchedKeyOf(coop::element::ElementId eid) {
    if (eid == coop::element::kInvalidId) return {};
    void* actor = ResolveLiveActorByEid(eid);
    if (!actor) return {};
    std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (key == L"None") return {};
    if (key.size() > 31) key.resize(31);
    return key;
}

// The wire key's bytes against a watched key, ASCII widened as the dispatcher builds its own copy.
bool WireKeyIs(const std::wstring& key, const coop::net::WireKey& wire) {
    if (key.empty() || key.size() != wire.len) return false;
    for (uint8_t i = 0; i < wire.len && i < 31; ++i)
        if (key[i] != static_cast<wchar_t>(static_cast<unsigned char>(wire.data[i]))) return false;
    return true;
}

// A guest's destroy of a base computer part (coop/props/named_child) is refused: the part and its element's row stay.
coop::net::RefusalTally g_partRefusals{"prop_destroy"};

// `key` in a guest's destroy names a part. [dev] destroy: the drill's red arm leaves the test out.
bool GuestNamesPart_(int senderSlot, const std::wstring& key) {
    return senderSlot > 0 && coop::named_child::IsNamedKey(key) && !coop::named_child::Red("destroy");
}

DestroyApply RefusePartDestroy_(int senderSlot, const char* why) {
    g_partRefusals.Note(static_cast<uint8_t>(senderSlot), why, coop::net::RefusalTally::Clock::now());
    return DestroyApply::NotFound;
}

// The cached destroy UFunction for receiver-side destroys.
void* g_destroyActorFn = nullptr;
ue_wrap::CachedObjRef g_actorCls;  // a slot-validated, self-healing cache

bool ResolveDestroyFn() {
    if (g_destroyActorFn && g_actorCls.Alive()) return true;
    g_actorCls.Set(R::FindClass(P::name::ActorClassName));
    if (!g_actorCls.Raw()) return false;
    g_destroyActorFn = R::FindFunction(g_actorCls.Raw(), P::name::DestroyActorFn);
    return g_destroyActorFn != nullptr;
}

}  // namespace

// Drop a Prop mirror by the sender's eid. The drain pattern lives inside the manager's Take
// (extract under lock, destruct outside). Idempotent; Take rather than Drop, so the drained
// log line fires only when a mirror was present.
void UnregisterPropMirror(coop::element::ElementId eid) {
    if (eid == 0u || eid == coop::element::kInvalidId) return;
    auto drained = coop::element::PropMirrors().Take(eid);
    if (!drained) return;
    // Evict the client held-pose map symmetrically (populated at RegisterPropMirror): this is the
    // general mirror-teardown chokepoint, so it also covers a kerfur prop mirror dropped by a
    // plain destroy. A no-op for a non-kerfur mirror and on the host.
    coop::kerfur_entity::ForgetKerfurPropMirror(drained->GetActor());
    UE_LOGI("remote_prop::UnregisterPropMirror: eid=%u drained", eid);
    // drained falls out of scope here; the element destructor unregisters the mirror.
}

namespace {

// The terminal local teardown of a resolved doomed actor, shared by the in-time destroy and
// the deferred re-apply: clear any drive, release a local grab, echo-suppress, then destroy.
// Game thread.
void DestroyResolvedLocalActor_(void* actor, const std::wstring& keyW,
                                const coop::net::PropDestroyPayload& payload, void* localPlayer) {
    if (!ResolveDestroyFn()) {
        UE_LOGW("remote_prop::OnDestroy: K2_DestroyActor UFunction unresolved -- dropping");
        return;
    }
    UE_LOGI("remote_prop::OnDestroy: key '%ls' eid=%u -> destroying local actor %p",
            keyW.c_str(), payload.elementId, actor);
    if (ue_wrap::prop::IsChipPile(actor) || ue_wrap::prop::IsGarbageClump(actor)) {
        UE_LOGI("[PILE] CLIENT destroy eid=%u -> mirror %p removed (the pile/clump vanished here too, "
                "matching the host)", payload.elementId, actor);
    }
    // Clear any slot's drive on this prop, so nothing drives a destroyed actor next tick (the
    // drive table lives in remote_prop_drive.cpp).
    ClearAnyDriveFor(actor);
    // If this peer's local player is grabbing the doomed actor, tear the grab down cleanly first
    // (a no-op when not grabbed).
    ue_wrap::engine::ReleaseMainPlayerGrabIfHolding(localPlayer, actor);
    // Mark before the engine call, so our destroy observer sees it and skips the broadcast (an
    // echo).
    coop::prop_echo_suppress::MarkIncomingDestroy(actor);
    // Unpin first: a nativized runtime pile mirror is GC-pinned (no save or world reference stops
    // GC), and a rooted pending-kill actor would leak its object-array slot forever. A harmless
    // no-op on a save-loaded native or a keyed prop.
    coop::trash_mirror::Unpin(actor);
    EndingClientCopy(actor);
    R::CallFunction(actor, g_destroyActorFn, nullptr);
}

// The core handler. With allowDefer, the in-time event path: if the doomed save-loaded prop
// has not materialised on this peer yet (it loads on its own timeline and the host's destroy
// raced ahead), the destroy is queued on the drain-edge order owner and re-applied after the
// bind at the quiescence sweep, never dropped, since a destroy dropped before the load left
// the prop to load unopposed, a duplicate. Without it, the deferred re-apply: a still-missing
// actor answers NotFound and a key the index cannot answer yet NotYet, both staying queued.
// Applied iff a local actor was destroyed or a mirror retired. Game thread.
DestroyApply OnDestroyImpl_(const coop::net::PropDestroyPayload& payload, void* localPlayer, int senderSlot,
                            bool allowDefer, coop::element::ElementId* endedByKey = nullptr) {
    // Dispatched from the event drain on the game thread.
    UE_ASSERT_GAME_THREAD("g_drives (remote_prop::OnDestroy)");
    // A spawn still waiting on its class's load (class_load_wait::ParkSpawn, marked in bind_wait) for this eid ends here:
    // it is never spawned, and the messages held for its bind have nothing to reach.
    if (payload.elementId != 0 && payload.elementId != coop::element::kInvalidId &&
        coop::element::class_load_wait::Cancel("PropSpawn", payload.elementId)) {
        UE_LOGI("remote_prop::OnDestroy: eid=%u -- its spawn was waiting on a class load and is cancelled; it will "
                "never spawn", payload.elementId);
        coop::element::bind_wait::GiveUp(payload.elementId, "destroyed while its class was loading");
        coop::bury_client::OnPropEnded(payload.elementId);   // a grab mound parked for a prop that will not come
        return DestroyApply::Applied;
    }
    // A trash mirror is retired through its own teardown, which releases the GC pin it owns;
    // destroying the actor by any other route leaves it pinned, and a rooted pending-kill actor
    // anchors its whole world. Trash rides an empty key and an eid; return before the keyed path.
    if (payload.elementId != 0 && payload.elementId != coop::element::kInvalidId &&
        IsTrashMirrorEid_(payload.elementId)) {
        // A destroyed carried clump clears the local carry-state toggle too (the host aborted the
        // carry), else the next use press throws a dead eid forever. The retire clears the drive.
        coop::trash_channel::ClearClientCarry(payload.elementId);
        coop::trash_mirror::Retire(payload.elementId, /*authoritative=*/true);
        return DestroyApply::Applied;
    }
    const std::wstring keyW = KeyToWString(payload.key);
    // A sender slot above 0 is a guest's word, on the host or relayed to a client. It is judged by the wire's key here
    // and by the resolved actor's own below, both before anything of the element is dropped.
    if (GuestNamesPart_(senderSlot, keyW))
        return RefusePartDestroy_(senderSlot, "the destroy's key names a part of the base computer");
    // Resolve the doomed actor before draining the mirror, and eid first: the eid rides the wire
    // exactly, so identity survives key divergence, and a mirror bound under a synthetic row key
    // (the ghost-adopt path) carries a local random actor key the sender's key can never match;
    // key first leaked that actor, the drain dropping the row that held the pointer while the
    // key lookup found nothing. The MTA entity-remove shape resolves by element id only; the key
    // stays as the join-bootstrap fallback for eids this peer has no row for. The drain must
    // come after this lookup, since draining first makes the eid resolve null and the mirror is
    // never destroyed.
    void* actor = nullptr;
    if (payload.elementId != 0 && payload.elementId != coop::element::kInvalidId) {
        actor = ResolveLiveActorByEid(payload.elementId);
    }
    if (!actor && !keyW.empty()) {
        // The re-apply keeps its attempt while the key index cannot answer yet (a prop still loading
        // may hold the key, for at most the index's 5 s bound per birth), within the queue's own bound
        // for that; the wire path takes it as no holder, which Find counts.
        if (allowDefer) {
            actor = coop::prop_key_index::Find(keyW);
        } else if (coop::prop_key_index::Resolve(keyW, &actor) == coop::prop_key_index::Read::Pending) {
            return DestroyApply::NotYet;
        }
        // The destroy names an element and the key resolved an actor that is bound to a different
        // one: that actor is another incarnation carrying the same key (a re-creation), not the
        // doomed element. Refuse it and take the miss path below, so the destroy waits for its own
        // target instead of killing the newer one. An actor with no element of its own (a native
        // not yet bound) is the key fallback's intended target.
        if (actor && payload.elementId != 0 && payload.elementId != coop::element::kInvalidId) {
            const coop::element::ElementId ownEid = coop::element::Registry::Get().EidForActor(actor);
            if (ownEid != 0 && ownEid != coop::element::kInvalidId && ownEid != payload.elementId) {
                UE_LOGI("remote_prop::OnDestroy: key '%ls' resolves to an actor bound to eid=%u, not the "
                        "destroy's eid=%u -- another incarnation of the key, not destroyed",
                        keyW.c_str(), static_cast<unsigned>(ownEid), payload.elementId);
                actor = nullptr;
            }
        }
    }
    if (actor && senderSlot > 0 && GuestNamesPart_(senderSlot, ue_wrap::prop::GetInteractableKeyString(actor)))
        return RefusePartDestroy_(senderSlot, "the destroy resolves to a part of the base computer");
    // Now drain the wire-received mirror element. It must vacate the registry whether or not the
    // local actor still exists (an echo bounce where we initiated the destroy and the actor is
    // already gone); after the eid resolution above, so that lookup could still see it. A silent
    // no-op for unknown eids.
    // The eid ends here, so messages held for a bind that was still to come have nothing to reach.
    coop::element::bind_wait::GiveUp(payload.elementId, "the prop was destroyed before its bind");
    coop::physmods_ask::OnTaken(payload.elementId, false);  // a module that ended holds no slot
    coop::bucket_sync::OnElementEnded(payload.elementId);   // a bucket's row that waited for a bind that will not come
    if (g_elementEnded) g_elementEnded(payload.elementId);   // and a blade's stick row
    coop::bury_client::OnPropEnded(payload.elementId);      // a grab mound parked for a prop that will not come
    coop::voice::toy::client::OnElementEnded(payload.elementId);  // the mirror goes now, so the death seam cannot name it
    UnregisterPropMirror(payload.elementId);
    if (!actor) {
        if (keyW.empty() &&
            (payload.elementId == 0 || payload.elementId == coop::element::kInvalidId)) {
            UE_LOGW("remote_prop::OnDestroy: empty key AND no eid -- dropping");
            return DestroyApply::NotFound;
        }
        if (allowDefer) {
            // Destroy-before-load is a load-tail bridge: defer only while the world is still
            // async-loading, where the doomed save prop may yet materialise. In steady state there
            // is no before-load: an absent eid is a host-only or already-gone prop this peer never
            // mirrored, and the destroy is an idempotent no-op. Arming it would pin the order
            // owner's pending-work flag forever and run the full-array reconcile several times a
            // second in perpetuity. The host has no load tail at all: its world is its own, its
            // quiescence latch is a client's join sweep and never fires there, and the drain that
            // applies a deferred destroy is client-only, so on the host it is always this no-op.
            if (coop::prop_element_tracker::SessionIsHost() ||
                coop::join_membership_sweep::HasLoadTailQuiesced()) {
                UE_LOGI("remote_prop::OnDestroy: key '%ls' eid=%u no local actor in STEADY state (the host, or load tail "
                        "quiesced) -- no-op drop (nothing to destroy; not a before-load race; no perpetual defer)",
                        keyW.c_str(), payload.elementId);
                return DestroyApply::NotFound;
            }
            // Pre-quiescence, a genuine before-load race: hand the destroy to the drain-edge order
            // owner instead of dropping it; it re-applies at the quiescence sweep, after the bind,
            // so delivery order cannot leak a duplicate, and the order owner drops it if the target
            // never loads.
            UE_LOGI("remote_prop::OnDestroy: key '%ls' eid=%u has no local actor YET -- DEFERRING to the "
                    "quiescence drain-edge (destroy-before-load; the order owner applies it post-bind)",
                    keyW.c_str(), payload.elementId);
            coop::element::quiescence_drain::ArmPendingDestroy(payload);
        } else {
            UE_LOGI("remote_prop::OnDestroy: key '%ls' eid=%u still has no local actor -- keep pending",
                    keyW.c_str(), payload.elementId);
        }
        return DestroyApply::NotFound;
    }
    if (endedByKey && payload.elementId == 0) *endedByKey = coop::element::Registry::Get().EidForActor(actor);
    if (senderSlot >= 0)
        for (DestroyHeardFn fn : g_destroyHeard) fn(senderSlot, actor);
    DestroyResolvedLocalActor_(actor, keyW, payload, localPlayer);
    return DestroyApply::Applied;
}

}  // namespace

coop::element::ElementId OnDestroy(const coop::net::PropDestroyPayload& payload, void* localPlayer, int senderSlot) {
    // Counts PropDestroy messages from the watched slot only: the kerfur synthetic OnDestroy(..., 0)
    // on a client is slot 0, never the watched client slot, so it cannot reach the count. A message that
    // names no eid counts for the eid whose recorded key it carries: the host resolves it by key too.
    if (senderSlot == g_wireWatch.slot) {
        if (payload.elementId != 0 && payload.elementId != coop::element::kInvalidId) {
            if (payload.elementId == g_wireWatch.a) ++g_wireWatch.countA;
            else if (payload.elementId == g_wireWatch.b) ++g_wireWatch.countB;
        } else if (payload.elementId == 0) {
            if (WireKeyIs(g_wireWatch.keyA, payload.key)) ++g_wireWatch.countA;
            else if (WireKeyIs(g_wireWatch.keyB, payload.key)) ++g_wireWatch.countB;
        }
    }
    coop::element::ElementId ended = coop::element::kInvalidId;
    OnDestroyImpl_(payload, localPlayer, senderSlot, /*allowDefer=*/true, &ended);
    return ended;
}

void ResetWireDestroys() { g_wireWatch = WireWatch{}; }

void FlushDestroyRefusals() {
    if (g_partRefusals.Open()) g_partRefusals.Flush(coop::net::RefusalTally::Clock::now());
}

namespace dev {
void WatchWireDestroys(int slot, coop::element::ElementId a, coop::element::ElementId b) {
    g_wireWatch = WireWatch{slot, a, b, WatchedKeyOf(a), WatchedKeyOf(b), 0, 0};
}

uint32_t WireDestroysNaming(coop::element::ElementId eid) {
    if (eid == coop::element::kInvalidId) return 0;
    if (eid == g_wireWatch.a) return g_wireWatch.countA;
    if (eid == g_wireWatch.b) return g_wireWatch.countB;
    return 0;
}
}  // namespace dev

void SetElementListener(ElementBoundFn bound, ElementEndedFn ended) {
    UE_ASSERT_GAME_THREAD("remote_prop::SetElementListener");
    g_elementBound = bound;
    g_elementEnded = ended;
}

void NoteElementBound(uint32_t eid, void* actor) {
    if (g_elementBound) g_elementBound(eid, actor);
}

void AddDestroyListener(DestroyHeardFn fn) {
    if (fn && std::find(g_destroyHeard.begin(), g_destroyHeard.end(), fn) == g_destroyHeard.end())
        g_destroyHeard.push_back(fn);
}

// The deferred re-apply, called by the drain-edge order owner at the quiescence sweep.
// Resolves the local player itself (the sweep has no caller-passed pawn). Applied iff the doomed
// actor has now loaded and was destroyed, so the owner erases it from the pending queue;
// NotFound and NotYet keep it queued. Never re-arms.
DestroyApply TryApplyDestroy(const coop::net::PropDestroyPayload& payload) {
    void* localPlayer = coop::players::Registry::Get().Local();
    return OnDestroyImpl_(payload, localPlayer, /*senderSlot=*/-1, /*allowDefer=*/false);
}

bool SubscribeJudgedDestroy(JudgedDestroyFn fn) {
    UE_ASSERT_GAME_THREAD("remote_prop::SubscribeJudgedDestroy");
    if (!fn) return false;
    for (size_t i = 0; i < g_judgedSubs.size(); ++i)
        if (g_judgedSubs[i] == fn) return true;
    g_judgedSubs.push_back(fn);
    return true;
}

DestroyApply DestroyJudged(const coop::net::PropDestroyPayload& payload, int senderSlot, coop::net::PropActFamily family) {
    void* localPlayer = coop::players::Registry::Get().Local();
    // The seams drill's red arm (never set): the pair is not announced and the destroy runs all the same.
    static const bool redSkips = coop::config::ResolveEnum(coop::config_registry::rows::seams_red) == "commit";
    // Nobody listening: the destroy alone, and no key read.
    void* const actor = !g_judgedSubs.empty() && !redSkips ? ResolveLiveActorByEid(payload.elementId) : nullptr;
    if (!actor) return OnDestroyImpl_(payload, localPlayer, senderSlot, /*allowDefer=*/false);
    ue_wrap::CachedObjRef before;
    before.Set(actor);
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    for (size_t i = 0; i < g_judgedSubs.size(); ++i)
        g_judgedSubs[i](senderSlot, family, payload.elementId, actor, key, false, JudgedPhase::Before);
    const DestroyApply applied = OnDestroyImpl_(payload, localPlayer, senderSlot, /*allowDefer=*/false);
    const bool destroyed = !before.Is(actor);
    for (size_t i = 0; i < g_judgedSubs.size(); ++i)
        g_judgedSubs[i](senderSlot, family, payload.elementId, nullptr, key, destroyed, JudgedPhase::After);
    return applied;
}

JudgedEnding ReadEnding(void* prop) {
    JudgedEnding e;
    e.prop.Set(prop);
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(prop);
    e.payload.elementId = eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(prop);
    if (key != L"None") coop::net::WireKeyFromString(key, e.payload.key);
    return e;
}

bool EndJudged(coop::net::Session& session, const JudgedEnding& ending, int senderSlot, coop::net::PropActFamily family,
               int skipSlot) {
    if (void* const actor = ending.prop.Get()) {
        DestroyJudged(ending.payload, senderSlot, family);
        if (ending.prop.Is(actor)) return false;
    } else {
        // Already ended by the act's own call. No judged destroy: with the actor gone, its key would find a sibling that
        // shares it.
        UnregisterPropMirror(ending.payload.elementId);
    }
    coop::kerfur_entity::ReleaseKerfurForEid(ending.payload.elementId);
    session.SendReliable(coop::net::ReliableKind::PropDestroy, &ending.payload, sizeof(ending.payload), skipSlot);
    return true;
}

void ConsumeLocalActor(void* actor) {
    // An echo-suppressed local destroy, used by the spawn receiver to consume this peer's own copy
    // of a shared world chipPile when the other peer grabbed theirs (the pile is a separate local
    // object with no cross-peer id, destroyed directly, by position). The mark makes our own
    // destroy observer skip re-broadcasting it: a local consume, not a new authoritative destroy.
    UE_ASSERT_GAME_THREAD("ConsumeLocalActor (K2_DestroyActor)");
    if (!actor || !R::IsLive(actor)) return;
    if (!ResolveDestroyFn()) {
        UE_LOGW("remote_prop::ConsumeLocalActor: K2_DestroyActor unresolved -- cannot consume %p", actor);
        return;
    }
    coop::prop_echo_suppress::MarkIncomingDestroy(actor);
    // A pinned materialised native reaching here (a redundant convert-landed pile the save load
    // consumes) must be unpinned first: destroying a rooted actor only sets pending kill while
    // the root keeps it alive, a live orphan. The same release the authoritative destroy path
    // does; a no-op on an unpinned game native.
    coop::trash_mirror::Unpin(actor);
    EndingClientCopy(actor);
    R::CallFunction(actor, g_destroyActorFn, nullptr);
}

void EndingClientCopy(void* actor) {
    if (!actor || !coop::prop_element_tracker::SessionIsClient()) return;
    if (coop::dev::guest_acts_red::Is("ghost")) return;
    ue_wrap::drone::MarkSackTaken(actor);
}

// The echo-suppressed retire of the old rendering after a convert rebind (declared in
// remote_prop_internal.h, so the convert TU calls it without touching the destroy function):
// clear any drive, then the echo-suppressed destroy.
void DestroyEchoSuppressed(void* actor) {
    if (!actor) return;
    ClearAnyDriveFor(actor);
    if (ResolveDestroyFn()) {
        coop::prop_echo_suppress::MarkIncomingDestroy(actor);
        EndingClientCopy(actor);
        R::CallFunction(actor, g_destroyActorFn, nullptr);
    } else {
        // Drop with a warning, as the other destroy paths do, not a silent no-op.
        UE_LOGW("remote_prop::DestroyEchoSuppressed: K2_DestroyActor unresolved -- actor %p not destroyed", actor);
    }
}

}  // namespace coop::remote_prop
