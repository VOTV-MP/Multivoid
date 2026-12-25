// coop/props/remote_prop_spawn.cpp -- the PropSpawn receiver: a wire prop resolves to a local actor
// by exact key, by eid (trash), by a position bind (a keyless pile in the join bracket) or by a
// fuzzy same-class match within 30 cm, converges it to the host's transform when it diverged, and
// binds it as the mirror; with no match a fresh mirror is materialised (prop_fresh_spawn.cpp).

#include "coop/props/remote_prop_spawn.h"

#include "coop/props/trash_pile_sync.h"  // the sweep's death-watch unwatch
#include "coop/props/bracket_position_wait.h"  // a position match inside the snapshot bracket waits

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/creatures/kerfur_entity.h"  // GetKerfurMirrorEidForActor, the grab guard's kerfur exemption
#include "coop/creatures/kerfur_prop_adoption.h"  // a kerfur prop's fuzzy miss defers to the polled adoption
#include "coop/creatures/kerfur_reconcile.h"  // the post-quiescence retry of the kerfur off-to-active retire
#include "coop/element/bind_wait.h"      // MarkDeferred: the kerfur prop's adoption is a deferred bind; GiveUp: an unresolvable class
#include "coop/element/class_load_wait.h"  // ParkSpawn: a spawn waiting on its class load
#include "coop/element/mirror_defer.h"  // hide a fresh host mirror until the reveal
#include "coop/element/quiescence_drain.h"  // ArmHostVacateTwin: a row whose twin at the key has the other form
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"    // CollectHandAxisActors: the hand axis is not adoptable
#include "coop/player/players_registry.h"  // kMaxPeers (the hand-axis buffer)
#include "coop/props/copy_lock.h"  // HoldAtRest: a joiner's part of the base computer
#include "coop/props/named_child.h"  // a row for a part of the base computer names this machine's five first
#include "coop/props/pile_look.h"
#include "coop/props/pile_spawn_bind.h"  // the pile's spawn-time twin destroy and adopt
#include "coop/props/join_membership_sweep.h"  // the claim set and the divergence sweep
#include "coop/dev/bury_drill_throw.h"   // [dev] the swing_pile arm's pile applies
#include "coop/dev/spawn_order_probe.h"  // the keyless load-spawn coverage probe
#include "coop/dev/join_window_pos_trace.h"  // the keyed-prop join-window position trace
#include "coop/dev/spawn_match_probe.h"  // the fuzzy-match candidate set and the adoption watch
#include "coop/props/save_identity_bind.h"     // the eid-range bind summary at quiescence
#include "coop/props/snapshot_census.h"  // the per-class completeness floor for the claim sweep
#include "coop/dev/force_overdestroy_test.h"  // dev-only: floor-disable toggle for the controlled proof
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"  // a key on the wire to a live actor
#include "ue_wrap/core/object_index.h"  // ClassByName -- the host's O(1) class resolve for a client's spawn
#include "coop/props/prop_drive_stream.h"  // IsParked: a prop the host's driven stream owns
#include "coop/props/prop_snapshot.h"      // ExpressIncrementalSpawn, the handback re-express
#include "coop/props/prop_fresh_spawn.h"   // the deferred-spawn materialiser
#include "coop/props/prop_lifecycle.h"
#include "coop/props/prop_stick_sync.h"    // ConvergeStuck, a wall-attach copy's stuck state
#include "coop/props/prop_pry_sync.h"      // ConvergePried: a pried radiator's broken joints, from the host's row
#include "coop/props/prop_throw.h"         // SeqFor: the actor this peer just threw or swung is not converged
#include "coop/props/prop_wire_parity.h"   // the shared physics and collision helpers
#include "coop/props/remote_prop.h"
#include "coop/props/trash_mirror.h"  // a rooted real chipPile native as the pile mirror
#include "coop/world/bury/bury_client.h"  // OnPropEnded: a grab mound parked for a prop that will never bind
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD -- the no-mutex contract tripwire
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>   // getenv, the read-only pile-delta probe gate
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::remote_prop_spawn {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// The shared physics and collision helpers (prop_wire_parity) under local names.
using coop::prop_wire_parity::ConvergeFrozenSleep;
using coop::prop_wire_parity::ReconcileToHostPhysics;
using coop::prop_wire_parity::RestoreCollisionIfNeeded;
using coop::prop_wire_parity::RestoreSpParityPhysicsAfterConverge;

}  // namespace

// A wide string from a WireClassName, lossless for ASCII; shared with remote_prop::OnConvert.
std::wstring ClassNameToWString(const coop::net::WireClassName& cn) {
    std::wstring s;
    s.reserve(cn.len);
    for (uint8_t i = 0; i < cn.len && i < 63; ++i) {
        s.push_back(static_cast<wchar_t>(static_cast<unsigned char>(cn.data[i])));
    }
    return s;
}

// The host-authority gate: true when the resolved actor is the host's own (a live non-mirror
// local, or an untracked world actor) and the peer's PropSpawn was answered with a handback (the
// actor enrolled if untracked, under its own key, and re-expressed under the host identity); the
// caller then returns without claiming, rekeying, converging or binding. False on a client, for
// the host's own word, or for a client-band mirror prior (the normal adopt path).
static bool HostAuthorityHandback_(void* actor, const std::wstring& keyW,
                                   const std::wstring& classW, int senderSlot,
                                   const char* how) {
    if (senderSlot == 0 || !actor) return false;               // the host's own word never conflicts with itself
    if (!coop::prop_element_tracker::SessionIsHost()) return false;
    const coop::element::ElementId prior = coop::element::Registry::Get().EidForActor(actor);
    if (prior != coop::element::kInvalidId) {
        coop::element::Element* pe = coop::element::Registry::Get().Get(prior);
        if (pe && pe->IsMirror()) return false;                // client-born prop we mirror -> idempotent adopt path
    }
    // A live non-mirror local or an untracked world actor: host-authoritative.
    if (prior == coop::element::kInvalidId) {
        const std::wstring ownKey = ue_wrap::prop::GetInteractableKeyString(actor);
        coop::prop_element_tracker::MarkPropElement(
            actor, (ownKey == L"None") ? std::wstring() : ownKey, R::ClassNameOf(actor),
            coop::prop_element_tracker::EnrollSource::kExpressSeam);
    }
    const coop::element::ElementId hostEid =
        coop::prop_element_tracker::GetPropElementIdForActor(actor);
    ue_wrap::FVector hl{};
    const bool hlRead = E::TryGetActorLocation(actor, hl);
    UE_LOGW("remote_prop::OnSpawn: HOST-AUTHORITY HANDBACK (%s) -- slot=%d PropSpawn wire-eid names our own "
            "actor %p (host eid=%u key='%ls' cls='%ls' loc=(%.1f,%.1f,%.1f)%s); refusing peer-band rekey/bind, "
            "re-expressing under the host identity",
            how, senderSlot, actor,
            (hostEid == coop::element::kInvalidId) ? 0u : static_cast<unsigned>(hostEid),
            keyW.c_str(), classW.c_str(), hl.X, hl.Y, hl.Z, hlRead ? "" : " (unread)");
    if (coop::kerfur_entity::IsKerfurActor(actor)) {
        UE_LOGW("remote_prop::OnSpawn: handback target is a KERFUR -- enroll only; KerfurConvert owns "
                "kerfur delivery (no generic re-express)");
        return true;
    }
    coop::prop_snapshot::ExpressIncrementalSpawn(actor);
    return true;
}

// The adopt of a position match: the actor the caller chose within the fuzzy radius becomes the
// mirror of the wire prop. The host-authority gate, the claim, the held and drive guards, the
// converge, the rekey and the mirror binding; every path ends the spawn.
void AdoptByPosition(const coop::net::PropSpawnPayload& payload, int senderSlot,
                     void* fuzzy, void* localPlayer) {
    using ue_wrap::ParamFrame;
    using ue_wrap::Call;
    const std::wstring classW = ClassNameToWString(payload.className);
    const std::wstring keyW   = coop::remote_prop::KeyToWString(payload.key);
    // Host authority before the fuzzy rekey: the setKey below would rekey the host's own actor
    // to the peer's key, an identity theft no later wall can undo.
    if (HostAuthorityHandback_(fuzzy, keyW, classW, senderSlot, "fuzzy")) return;
    // The claim, as on the exact-key path; it covers the early returns below.
    coop::join_membership_sweep::RecordClaimIfTracking(fuzzy);
    // Past every gate: this actor is the adoption, whichever of the three bindings below runs.
    float takenDistCm = -1.f;
    if (coop::dev::spawn_match_probe::IsEnabled()) {
        ue_wrap::FVector at{};
        if (ue_wrap::engine::TryGetActorLocation(fuzzy, at)) {
            const float dx = at.X - payload.locX, dy = at.Y - payload.locY, dz = at.Z - payload.locZ;
            takenDistCm = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    }
    coop::dev::spawn_match_probe::NoteFuzzyBound(fuzzy, payload.elementId, keyW, takenDistCm);
    // The local-held guard, as on the exact-key path (reached when an earlier bracket rekeyed
    // the held prop and this one fuzzy-matches it); the rekey is skipped too, and correctness
    // rides the eid binding.
    if (ue_wrap::engine::IsMainPlayerGrabbing(localPlayer, fuzzy)) {
        UE_LOGI("remote_prop::OnSpawn: fuzzy match '%ls' is held by the LOCAL player -- skipping reconcile/converge/rekey (local grab owns it)",
                classW.c_str());
        coop::remote_prop::RegisterPropMirror(payload.elementId, fuzzy, keyW, classW, senderSlot);
        return;
    }
    // The exact-key drive guard's mirror: a match under active kinematic drive is not
    // converged.
    if (coop::remote_prop::IsActorUnderAnyDrive(fuzzy) || coop::prop_drive_stream::IsParked(fuzzy)) {
        UE_LOGI("remote_prop::OnSpawn: Gap-I-1 fuzzy match '%ls' -> under a held or driven stream -- skipping (the stream owns position)",
                classW.c_str());
        // The mirror binding on the drive-skip path too, or Registry::Get(eid) would never
        // resolve for a fuzzy, drive-skipped prop.
        coop::remote_prop::RegisterPropMirror(payload.elementId, fuzzy, keyW, classW, senderSlot);
        return;
    }
    UE_LOGI("remote_prop::OnSpawn: Gap-I-1 FUZZY MATCH '%ls' (wire key '%ls') -> existing actor %p within %.1f cm -- de-duping, converging transform + rekeying",
            classW.c_str(), keyW.c_str(), fuzzy, kFuzzyRadiusCm);
    // The kinematic converge and restore, as on the exact-key diverged branch.
    coop::prop_wire_parity::NoteCorrection(fuzzy, ue_wrap::FVector{payload.locX, payload.locY, payload.locZ},
                                           "spawn-adopt");
    ReconcileToHostPhysics(fuzzy, payload.physFlags);
    ue_wrap::engine::SetActorLocation(fuzzy,
        ue_wrap::FVector{payload.locX, payload.locY, payload.locZ});
    ue_wrap::engine::SetActorRotation(fuzzy,
        ue_wrap::FRotator{payload.rotPitch, payload.rotYaw, payload.rotRoll});
    coop::prop_stick_sync::ConvergeStuck(fuzzy, payload.physFlags);
    coop::prop_pry_sync::ConvergePried(fuzzy, payload.physFlags, payload.pryMask, senderSlot);
    ConvergeFrozenSleep(fuzzy, payload.physFlags);
    RestoreSpParityPhysicsAfterConverge(fuzzy, payload.physFlags);
    // Rekey the matched actor to the wire Key: it otherwise keeps its client-local Key while
    // the host's PropPose carries the wire one, and the host's grab and move stream would be
    // dropped, a prop that de-duped but is invisible to the authoritative position stream.
    // Aprop_C.setKey updates the gamemode's key map; the old entry is harmless.
    if (void* propSetKeyFn = coop::prop_fresh_spawn::PropSetKeyFn()) {
        const R::FName keyFName = ue_wrap::fname_utils::StringToFName(keyW);
        if (keyFName.ComparisonIndex != 0) {
            ParamFrame sk(propSetKeyFn);
            if (sk.SetRaw(L"Key", &keyFName, sizeof(keyFName))) {
                if (Call(fuzzy, sk)) {
                    UE_LOGI("remote_prop::OnSpawn: Gap-I-1 rekey ok -- actor %p now has wire key '%ls' (FName idx=%u); subsequent PropPose resolves correctly",
                            fuzzy, keyW.c_str(), keyFName.ComparisonIndex);
                } else {
                    UE_LOGW("remote_prop::OnSpawn: Gap-I-1 rekey setKey ProcessEvent call failed -- prop unreachable via host PropPose");
                }
            } else {
                UE_LOGW("remote_prop::OnSpawn: Gap-I-1 rekey setKey 'Key' param not found");
            }
        } else {
            UE_LOGW("remote_prop::OnSpawn: Gap-I-1 rekey StringToFName('%ls') -> NAME_None; skipped",
                    keyW.c_str());
        }
    } else {
        UE_LOGW("remote_prop::OnSpawn: Gap-I-1 rekey skipped -- setKey UFunction unresolved");
    }
    // Track the matched actor under the wire key, as the other peers count it. The key index follows
    // the setKey above on its own; if setKey failed the actor does not carry the wire key and is
    // found by the eid binding below instead.
    coop::prop_element_tracker::TrackActorKey(fuzzy, keyW);
    // The collision restore, as on the exact-key path: the match came through the client's own
    // spawner with no collision, and the host's release would drop it through the floor.
    RestoreCollisionIfNeeded(L"fuzzy", classW, fuzzy);
    // The mirror binding: the actor now carries the wire Key, so PropPose and PropDestroy
    // resolve by key or eid.
    coop::remote_prop::RegisterPropMirror(payload.elementId, fuzzy, keyW, classW, senderSlot);
}

void OnSpawn(const coop::net::PropSpawnPayload& payload, int senderSlot,
             void* localPlayer, bool fromConvert, bool deferKerfur,
             void** outSpawned, bool skipBind) {
    if (outSpawned) *outSpawned = nullptr;  // cleared up-front; set only on a successful spawn
    using ue_wrap::ParamFrame;
    using ue_wrap::Call;
    const std::wstring classW = ClassNameToWString(payload.className);
    const std::wstring keyW   = coop::remote_prop::KeyToWString(payload.key);
    // The Aprop_C identity row (empty for a non-Aprop_C sender), for the fuzzy identity gate and
    // the pre-Finish write.
    const std::wstring propNameW = coop::remote_prop::KeyToWString(payload.propName);
    // A trash clump rides this pipeline identified by eid, not key (setKey does not stick on it):
    // key None, elementId set. Aprop_C keeps the keyed path.
    const bool eidOnly = (keyW.empty() || keyW == L"None");
    if (classW.empty() || (eidOnly && payload.elementId == 0)) {
        // "None" is FName(NAME_None) stringified; a prop with no key and no eid is a straggler,
        // dropped so it cannot loop the dedupe.
        UE_LOGW("remote_prop::OnSpawn: unkeyed + no eid (cls='%ls' key='%ls') -- dropping",
                classW.c_str(), keyW.c_str());
        return;
    }
    // The class, once, before anything is built. The HOST mirrors a CLIENT's spawn from the classes it holds:
    // a client's name never makes it load (class_resolve::Load::LookupOnly). A CLIENT mirrors the host's spawn
    // and loads a class it has not loaded, inside the per-tick load budget: past it the spawn is parked and
    // runs again next tick. A caller that takes the actor back through outSpawned cannot wait, and loads at once,
    // as does a spawn with no element id (a parked one is found again by its eid). The calls below ask again under
    // `load` and are answered from the resolver's cache.
    //
    // A parked spawn's eid is the one hold BIND-WAIT already is for a deferred bind (coop/element/bind_wait.h): the
    // park MARKS it, so a message that lands in the gap waits with the receivers that hold, a bind that takes
    // (RegisterPropMirror) releases the holds, a PropDestroy cancels the parked spawn (remote_prop_destroy), and a
    // class that cannot be resolved gives the eid up.
    namespace CR = ue_wrap::class_resolve;
    const bool host = coop::prop_element_tracker::SessionIsHost();
    const bool hasEid = payload.elementId != 0 && payload.elementId != coop::element::kInvalidId;
    const CR::Load load = host ? CR::Load::LookupOnly : CR::Load::Immediate;
    const CR::ClassState classState =
        CR::ResolveClass(classW.c_str(), ue_wrap::prop::PropFamily(),
                         host ? CR::Load::LookupOnly
                              : (outSpawned || !hasEid ? CR::Load::Immediate : CR::Load::Budgeted)).state;
    if (classState == CR::ClassState::Pending) {
        // The spawn waits for its class (coop/element/class_load_wait, which marks the eid in bind_wait). It ends bound
        // (a mirror row stands), given up, left to another owner's mark (a kerfur prop's adoption, a pile's pending
        // bind), or cancelled by the destroy. Nothing is logged for a spawn that waits: its line comes when it runs.
        const coop::net::PropSpawnPayload held = payload;
        const uint32_t eid = payload.elementId;
        coop::element::class_load_wait::ParkSpawn(
            "PropSpawn", classW, eid,
            [held, senderSlot, fromConvert, deferKerfur, skipBind] {
                OnSpawn(held, senderSlot, coop::players::Registry::Get().Local(), fromConvert, deferKerfur, nullptr,
                        skipBind);
            },
            [eid] { return coop::element::Registry::Get().Get(eid) != nullptr; });
        return;
    }
    if (classState != CR::ClassState::Found && hasEid) {
        coop::element::bind_wait::GiveUp(payload.elementId, "its class is not resolvable on this peer");
        coop::bury_client::OnPropEnded(payload.elementId);   // a grab mound parked for a prop that will never bind
    }
    UE_LOGI("remote_prop::OnSpawn: cls='%ls' key='%ls' name='%ls' loc=(%.1f, %.1f, %.1f) rot=(%.1f, %.1f, %.1f) physFlags=0x%02x",
            classW.c_str(), keyW.c_str(), propNameW.c_str(),
            payload.locX, payload.locY, payload.locZ,
            payload.rotPitch, payload.rotYaw, payload.rotRoll,
            static_cast<int>(payload.physFlags));
    // The trash path: a chip pile, a garbage clump or a variant, mirrored as the GAME's own actor
    // with its brain parked -- coop/props/trash_morph_gate refuses the three verbs a trash actor
    // uses to author its own morph on a client. It branches before the Aprop_C dedupe, converge
    // and physics machinery, because a pile is keyless and carries its identity as an eid. With
    // skipBind, OnConvert binds the element itself.
    if (ue_wrap::prop::IsTrashClassName(classW, load)) {
        // The sender's look of this pile, kept per eid: the bound actor takes it now, and an actor
        // bound later -- a pending own-save bind, a re-bind after GC churn -- takes it at the bind.
        coop::pile_look::OnHostLook(payload.elementId, payload.look, senderSlot);
        // If this eid already resolves to a live bound-mirror native, that native IS the mirror:
        // nothing to spawn and nothing to register.
        if (auto* be = coop::element::Registry::Get().Get(payload.elementId)) {
            void* bn = be->GetActor();
            // IsLiveByIndex, not IsLive: the cached actor is engine-owned, so only its
            // GUObjectArray slot is read, never a possibly freed pointer.
            if (bn && R::IsLiveByIndex(bn, be->GetInternalIdx()) &&
                coop::prop_element_tracker::IsBoundMirrorNative(bn)) {
                if (outSpawned) *outSpawned = bn;
                return;
            }
        }
        const bool isClump = ue_wrap::prop::IsClumpClassName(classW, load);
        const ue_wrap::FVector  loc{payload.locX, payload.locY, payload.locZ};
        const ue_wrap::FVector  scale{payload.scaleX, payload.scaleY, payload.scaleZ};
        const ue_wrap::FRotator rot{payload.rotPitch, payload.rotYaw, payload.rotRoll};
        // A pile inside the join bracket names an actor this client loaded from the same save, so
        // the answer is to BIND that actor, never to stand a copy beside it. The match is on the
        // pile's save-time position (stamped by the host's snapshot), the value both peers loaded:
        // a pile the host moved during the join window is expressed at the new spot while the
        // native loaded at the old, and matching on the live position went blind to it. With no
        // stamp (a mid-game spawn) the live position is the fallback.
        // The key's form is the form the save held. When it is not the row's form, the entity has
        // changed form since the capture (a pile grabbed in the window is a clump now; a clump that
        // landed is a pile): this client's own copy at the key is the STALE twin of an entity
        // expressed right here, so the row materialises below and the copy is retired on the host's
        // word, by position alone, once the row is bound.
        const bool twinIsClump = payload.hasMatchPos == coop::net::match_form::kClump;
        const bool formMoved   = payload.hasMatchPos != coop::net::match_form::kNone && twinIsClump != isClump;
        if (formMoved && coop::join_membership_sweep::IsClaimTrackingActive()) {
            coop::element::quiescence_drain::ArmHostVacateTwin(
                payload.elementId, ue_wrap::FVector{payload.matchX, payload.matchY, payload.matchZ});
        } else if (coop::join_membership_sweep::IsClaimTrackingActive()) {
            const ue_wrap::FVector matchPos =
                payload.hasMatchPos ? ue_wrap::FVector{payload.matchX, payload.matchY, payload.matchZ}
                                    : loc;
            if (void* own = coop::pile_spawn_bind::BindOwnSavePile(
                    payload, classW, matchPos, payload.hasMatchPos != 0, senderSlot,
                    coop::join_membership_sweep::ClaimedActors())) {
                if (outSpawned) *outSpawned = own;
                return;
            }
            if (payload.hasMatchPos) {
                // The client's async load tail has not reached this pile yet: the miss armed the
                // pending bind on the order owner, which binds the native when it appears. Standing
                // up a mirror for an actor the game is about to load itself is what produced the
                // duplicate the old twin destroy then had to clean up.
                return;
            }
            // No save-time stamp: a pile derived during the window, with no counterpart to wait
            // for. It falls through to the materialise below.
        }
        // Either form is the game's own actor, parked. Materialize binds and marks save-native
        // itself (unless skipBind, OnConvert's), and the bind gives the pile the look kept above.
        void* mirror = coop::trash_mirror::Materialize(payload.elementId, classW, payload.chipType,
                                                       loc, rot, scale, senderSlot, skipBind,
                                                       /*rebindInPlace=*/false, load);
        if (!mirror) {
            UE_LOGW("remote_prop::OnSpawn: trash mirror spawn FAILED for eid=%u class='%ls'",
                    payload.elementId, classW.c_str());
            return;
        }
        if (!skipBind) {
            // Hide the fresh mirror until the reveal: a moved-save pile (hasMatchPos) whose local
            // native at the old spot is still visible holds to quiescence; a derived or window pile
            // reveals at the curtain lift. A convert re-skin (skipBind) is OnConvert's.
            coop::mirror_defer::OnMirrorSpawned(payload.elementId, mirror, coop::mirror_defer::HideCollision::Keep,
                                                /*holdUntilQuiescence=*/payload.hasMatchPos != 0);
        }
        if (!isClump && !skipBind) coop::dev::bury_drill_throw::NotePileApplied(coop::dev::bury_drill_throw::PileRoute::Spawn, payload.elementId, mirror);   // [dev]
        if (outSpawned) *outSpawned = mirror;
        return;
    }
    // The dedupe: a local Aprop_C with the same Key already exists (both peers loaded the same
    // save, or a prior PropSpawn created it), so it is converged to the host's transform rather
    // than duplicated. The host-authority gate comes first: a peer PropSpawn (a held-item express) can resolve onto an actor the host already owns, and the old flow
    // rekeyed it to the peer's key or stacked a peer-band mirror over it, unbinding the host's own
    // identity (its destroy observer silenced). The actor is enrolled host-side under its own key
    // and re-expressed under the host identity; the sender adopts the host eid. A client-band
    // mirror prior falls through to the idempotent adopt; a kerfur is enrolled only (KerfurConvert
    // owns it).
    // A key of a base computer's part is one each machine writes on its own part: a client writes
    // its five before it asks for this one (coop/props/named_child).
    const bool namedChild = coop::named_child::IsNamedKey(keyW);
    if (namedChild && !host) coop::join_membership_sweep::TakeComputerParts();
    void* existing = nullptr;
    if (fromConvert) {
        // A convert re-skins an eid in place, and the old rendering is still at Registry::Get(E);
        // letting the dedupe resolve it would converge the morph onto the actor being replaced.
        // OnConvert captures and destroys the old rendering itself, so the dedupe is skipped whole.
    } else if (eidOnly) {
        // A clump dedupes by eid (the mirror binding), not key. IsLiveByIndex, never IsLive: a
        // purge frees the row's actor while the row lingers, and IsLive on the freed pointer can
        // read true.
        if (auto* e = coop::element::Registry::Get().Get(payload.elementId)) {
            void* a = e->GetActor();
            if (a && R::IsLiveByIndex(a, e->GetInternalIdx())) existing = a;
        }
    } else {
        existing = coop::prop_key_index::Find(keyW);
    }
    if (existing) {
        // Host authority first, before the claim, the physics branches, the converge and the bind.
        if (HostAuthorityHandback_(existing, keyW, classW, senderSlot, "exact-key")) return;
        // The claim: the host snapshot accounts for this pre-existing client actor, so the
        // unclaimed sweep at SnapshotComplete spares it; it covers the early returns below.
        coop::join_membership_sweep::RecordClaimIfTracking(existing);
        // The host's pry of this prop, before any early return below: a copy the stream parks, a hand holds or a throw owns
        // still takes the pry from its row. It touches no pose.
        coop::prop_pry_sync::ConvergePried(existing, payload.physFlags, payload.pryMask, senderSlot);
        // The read-only join-window trace: a keyed prop the host expresses onto our pre-existing
        // copy, with the host position, whether the host held it and an order stamp; no work when
        // disabled.
        if (!eidOnly && !fromConvert && !keyW.empty() && keyW != L"None" &&
            coop::dev::join_window_pos_trace::IsEnabled()) {
            const bool hostHeld = ue_wrap::engine::IsMainPlayerGrabbing(localPlayer, existing)
                               || coop::remote_prop::IsActorUnderAnyDrive(existing);
            coop::dev::join_window_pos_trace::NoteSnapshotExpression(
                keyW, static_cast<uint32_t>(payload.elementId), existing,
                ue_wrap::FVector{payload.locX, payload.locY, payload.locZ}, hostHeld);
        }
        // The local player's grab is authoritative for what they hold (symmetric with the remote
        // drive skip below): converging a held prop kinematic would break the live physics-handle
        // hold, so it is claimed and bound with no physics or transform touch.
        if (ue_wrap::engine::IsMainPlayerGrabbing(localPlayer, existing)) {
            UE_LOGI("remote_prop::OnSpawn: key '%ls' is held by the LOCAL player -- skipping reconcile/converge (local grab owns it)",
                    keyW.c_str());
            coop::remote_prop::RegisterPropMirror(payload.elementId, existing, keyW, classW, senderSlot);
            return;
        }
        // A prop under active kinematic drive (the host holds it) is not converged: the write would
        // stomp the drive for one frame, a visible pop until the next PropPose. The stream owns a
        // held prop's position.
        if (coop::remote_prop::IsActorUnderAnyDrive(existing) || coop::prop_drive_stream::IsParked(existing)) {
            UE_LOGI("remote_prop::OnSpawn: key '%ls' is under a held or driven stream -- skipping convergence (the stream owns position)",
                    keyW.c_str());
            // The mirror is still registered, so the sender's PropDestroy resolves by eid.
            coop::remote_prop::RegisterPropMirror(payload.elementId, existing, keyW, classW, senderSlot);
            return;
        }
        // The actor this peer threw or swung a moment ago (a throw's is the one the host spawned from the thrower's drop
        // intent): its copy is the flight, and the host's spawn pose is where it began. A converge here (the kinematic
        // toggle zeroes the body's velocity, then the teleport) would end the flight it is about to be the syncer of.
        // Bound, nothing else.
        if (coop::prop_throw::SeqFor(existing) != 0) {
            UE_LOGI("remote_prop::OnSpawn: key '%ls' is the prop this peer just threw or swung -- skipping convergence (its flight is the truth)",
                    keyW.c_str());
            coop::remote_prop::RegisterPropMirror(payload.elementId, existing, keyW, classW, senderSlot);
            return;
        }
        // An exact-key match is the same logical base-world prop, spawned by both peers at the same
        // position; a blind teleport to the host transform wakes its rigid body, and on a heavy
        // save the snapshot woke hundreds of resting bodies at once that never re-slept, a
        // permanent ~45 ms/frame physics cost (the client at ~20 fps against the host's 116). The
        // converge runs only when the prop actually moved (2 cm / 1 degree; deterministic base
        // spawns are sub-millimetre identical), so undisturbed scenery gets no write, no wake, no
        // spike.
        // A failed read is not known to be aligned: the host's transform, which is authoritative,
        // converges it like a divergence.
        ue_wrap::FVector curLoc{};
        ue_wrap::FRotator curRot{};
        const bool curRead = ue_wrap::engine::TryGetActorLocation(existing, curLoc);
        const bool rotRead = ue_wrap::engine::TryGetActorRotation(existing, curRot);
        const float dx = curLoc.X - payload.locX;
        const float dy = curLoc.Y - payload.locY;
        const float dz = curLoc.Z - payload.locZ;
        constexpr float kAlignedDistCm = 2.0f;   // squared-compared below
        constexpr float kAlignedAngDeg = 1.0f;
        const bool locAligned = curRead && (dx * dx + dy * dy + dz * dz)
                                               <= (kAlignedDistCm * kAlignedDistCm);
        auto angAligned = [](float a, float b) {
            float d = std::fabs(std::fmod(std::fabs(a - b), 360.0f));
            if (d > 180.0f) d = 360.0f - d;
            return d <= kAlignedAngDeg;
        };
        const bool rotAligned = rotRead
                             && angAligned(curRot.Pitch, payload.rotPitch)
                             && angAligned(curRot.Yaw,   payload.rotYaw)
                             && angAligned(curRot.Roll,  payload.rotRoll);
        if (locAligned && rotAligned) {
            // Aligned, the save-transfer common case: no transform write and no physics touch,
            // since the client's save-loaded copy already carries the exact single-player physics
            // state (simulating, asleep), which keeps it grabbable; an unconditional kinematic
            // reconcile here made every bound prop ungrabbable until a host grab.
            UE_LOGI("remote_prop::OnSpawn: key '%ls' resolves to live actor %p -- already aligned (d=%.2fcm), skipping teleport (no physics wake)",
                    keyW.c_str(), existing, std::sqrt(dx * dx + dy * dy + dz * dz));
            // Its stuck state, frozen and sleep still converge where they differ: a prop the host
            // stuck, froze or woke in place after the blob was cut. The game's own verbs, which wake
            // nothing that agrees.
            coop::prop_stick_sync::ConvergeStuck(existing, payload.physFlags);
            ConvergeFrozenSleep(existing, payload.physFlags);
        } else {
            UE_LOGI("remote_prop::OnSpawn: key '%ls' resolves to live actor %p -- diverged (d=%.1fcm%s), converging transform to host (loc=(%.1f,%.1f,%.1f))",
                    keyW.c_str(), existing, std::sqrt(dx * dx + dy * dy + dz * dz),
                    curRead ? (rotRead ? "" : ", rotation unread") : ", location unread", payload.locX, payload.locY,
                    payload.locZ);
            // The kinematic converge: kinematic before the teleport so the move neither wakes nor
            // ejects the body, then the single-player physics state restored at the host's rest
            // pose, where the body re-settles instead of storming.
            coop::prop_wire_parity::NoteCorrection(existing, ue_wrap::FVector{payload.locX, payload.locY, payload.locZ},
                                                   "spawn-converge");
            ReconcileToHostPhysics(existing, payload.physFlags);
            ue_wrap::engine::SetActorLocation(existing,
                ue_wrap::FVector{payload.locX, payload.locY, payload.locZ});
            ue_wrap::engine::SetActorRotation(existing,
                ue_wrap::FRotator{payload.rotPitch, payload.rotYaw, payload.rotRoll});
            // The host's stuck state, frozen and sleep after the move (the extinguisher it took off a
            // mount is no longer frozen there, a sign it pried is no longer on its wall), then the
            // simulate state the flags give.
            coop::prop_stick_sync::ConvergeStuck(existing, payload.physFlags);
            ConvergeFrozenSleep(existing, payload.physFlags);
            RestoreSpParityPhysicsAfterConverge(existing, payload.physFlags);
        }
        // The client's copy may have come through spawnedNaturally() in its own spawner, leaving
        // the mesh with no collision; the converge reuses the actor without a fresh Init, so the
        // default collision is restored, or a later host release drops the body through the floor.
        RestoreCollisionIfNeeded(L"exact-key", classW, existing);
        // Aligned or converged, the copy stands at the host's pose: a joiner's part of the computer is held there.
        if (!host) coop::copy_lock::HoldAtRest(existing);
        // No sleep write after a converge: a simulating body teleported into a divergent layout
        // penetrates and PhysX ejects it, and PutRigidBodyToSleep mid-depenetration dereferences
        // null inside PhysX. The mirror binding lets a later PropDestroy and every eid lookup
        // resolve here.
        coop::remote_prop::RegisterPropMirror(payload.elementId, existing, keyW, classW, senderSlot);
        return;
    }
    // A named part is this machine's own child actor or nothing: never matched by position, never spawned.
    if (namedChild) {
        UE_LOGW("remote_prop::OnSpawn: no part of the base computer here holds key '%ls' (cls='%ls' eid=%u slot=%d) "
                "-- refused", keyW.c_str(), classW.c_str(), payload.elementId, senderSlot);
        return;
    }
    // No exact key: the fuzzy dedupe for divergent-key, same-position spawns. The per-peer natural
    // spawners (mushrooms, underground garbage) place the same logical entity with different Keys
    // at slightly different positions on each peer, and without this the host's broadcast would
    // spawn a second prop beside the client's. Same class within 30 cm.
    // A clump skips the fuzzy dedupe (its rekey through setKey is meaningless) and goes to a fresh
    // eid-bound spawn.
    const ue_wrap::FVector fuzzyAnchor{payload.locX, payload.locY, payload.locZ};
    const bool traceFuzzy = coop::dev::spawn_match_probe::IsEnabled();
    ue_wrap::prop::NearbyTrace fuzzyTrace;
    // The hand axis is player expression, never a world entity, and this scan is where it can do
    // the most damage. A peer's display mirror is a real actor of the held item's class riding
    // that peer's hands, and the release broadcast a drop sends goes out BEFORE the HandItem that
    // empties the hand -- so when this scan runs the mirror is alive, the right class and inches
    // from the anchor, while the local world copy died at the pickup and cannot answer by key.
    // Adopting it rekeys the mirror to the wire key and binds the wire eid to an actor the hand
    // lane destroys one message later: the dropped prop never appears here, and its pose stream
    // addresses an actor that is gone. The same set prop_census hoists out of its own walk.
    void* handAxis[1 + coop::players::kMaxPeers];
    const ue_wrap::prop::NearbyExclusion notAdoptable{
        handAxis, coop::hand_item::CollectHandAxisActors(handAxis, 1 + coop::players::kMaxPeers)};
    // The fuzzy query reads the object index as it stands. The exact-key read caught it up on its
    // miss, unless it answered before reaching the catch-up (the key index not seeded, no world), so
    // it is caught up here too; with nothing queued that costs a check.
    if (!eidOnly) ue_wrap::object_index::DrainAll();
    void* fuzzy = eidOnly ? nullptr : ue_wrap::prop::FindNearbySameClass(
            classW,
            fuzzyAnchor,
            kFuzzyRadiusCm,
            propNameW == L"None" ? std::wstring() : propNameW,
            notAdoptable,
            traceFuzzy ? &fuzzyTrace : nullptr);
    if (traceFuzzy && !eidOnly) {
        coop::dev::spawn_match_probe::NoteFuzzyScan(payload.elementId, keyW, classW, propNameW,
                                                    fuzzyAnchor, fuzzyTrace);
    }
    // The kerfur anti-collision gate: a kerfur prop's Key is cross-peer stable (save-persisted), so
    // a fuzzy match whose key differs from the wire key is a different kerfur, never rekeyed or
    // stolen; the match is dropped and a fresh spawn follows. Kerfur only: the divergent-key
    // spawners keep the dedupe.
    if (fuzzy && classW.find(L"prop_kerfurOmega") != std::wstring::npos) {
        const std::wstring fuzzyKey = ue_wrap::prop::GetKeyString(fuzzy);
        if (!fuzzyKey.empty() && fuzzyKey != L"None" && fuzzyKey != keyW) {
            UE_LOGI("remote_prop::OnSpawn: kerfur fuzzy match (wire key '%ls') resolves to a neighbor with a "
                    "DIFFERENT key '%ls' -- anti-collision: not stealing it, fresh-spawning instead",
                    keyW.c_str(), fuzzyKey.c_str());
            fuzzy = nullptr;
        }
    }
    // Inside the snapshot bracket a position match waits for the bracket's end, where every waiting spawn is matched
    // to the free candidates nearest first: a neighbour whose own key has not arrived yet reads as unbound here, so
    // binding on arrival would let the bracket's eid order decide whose actor each key gets. Only the wire receive
    // edge waits (the convert and kerfur callers pass one of these arguments); it sits after the kerfur gate, so a
    // different-key kerfur never waits, and before the steal gate, which would judge by what has arrived so far.
    if (fuzzy && deferKerfur && !fromConvert && !outSpawned && !skipBind &&
        coop::props::bracket_position_wait::IsWaiting() &&
        coop::props::bracket_position_wait::Wait(payload, senderSlot))
        return;
    // The identity-steal gate: a fuzzy match already mirror-bound to a different eid is an
    // established cross-peer identity, a different prop within 30 cm (N same-spot placements arrive
    // back to back and the quiescence drain applies them in one batch); stealing it would chain N
    // placements onto one actor and leave N-1 host props invisible here. The steal is only correct
    // against a local actor with no cross-peer identity (the spawner twin, never wire-bound), so
    // only the wire-mirror rows are read: the manager mixes census-walk local rows with wire rows,
    // and an unfiltered scan would resolve a save-loaded mushroom's local eid and kill the
    // legitimate dedupe. A same-eid re-express keeps the converge.
    if (fuzzy) {
        const coop::element::ElementId mirrorEid =
            coop::remote_prop::ResolveMirrorEidByActor(fuzzy, /*wireMirrorOnly=*/true);
        if (mirrorEid != coop::element::kInvalidId &&
            static_cast<uint32_t>(mirrorEid) != payload.elementId) {
            UE_LOGI("remote_prop::OnSpawn: fuzzy match %p for wire key '%ls' is already mirror-bound to "
                    "eid=%u (wire eid=%u) -- an established identity is never position-stolen; "
                    "fresh-spawning instead",
                    fuzzy, keyW.c_str(), static_cast<unsigned>(mirrorEid), payload.elementId);
            fuzzy = nullptr;
        }
    }
    if (fuzzy) {
        AdoptByPosition(payload, senderSlot, fuzzy, localPlayer);
        return;
    }
    // No exact and no fuzzy match. A kerfur prop's save-loaded twin may still be async-loading (the
    // snapshot arrives before the load tail materialises it), so a fresh spawn now would duplicate
    // it; it defers to the polled class-and-pose adoption, which binds the twin when it appears or
    // fresh-spawns at quiescence. deferKerfur is false on that fallback and on a convert.
    if (deferKerfur && classW.find(L"prop_kerfurOmega") != std::wstring::npos) {
        coop::kerfur_prop_adoption::Arm(payload);
        // Messages for the eid wait for the adoption's bind (or its fresh spawn); an eid that has a row
        // is bound already and Arm did nothing.
        if (payload.elementId != 0 && payload.elementId != coop::element::kInvalidId &&
            !coop::element::Registry::Get().Get(payload.elementId))
            coop::element::bind_wait::MarkDeferred(payload.elementId, "kerfur prop awaiting its local twin");
        return;
    }
    // No local match anywhere: materialise a fresh mirror (prop_fresh_spawn); with skipBind,
    // OnConvert binds the element itself.
    void* spawned = coop::prop_fresh_spawn::Materialize(payload, senderSlot, classW, keyW,
                                                        propNameW, skipBind, load);
    if (spawned && outSpawned) *outSpawned = spawned;
}


}  // namespace coop::remote_prop_spawn
