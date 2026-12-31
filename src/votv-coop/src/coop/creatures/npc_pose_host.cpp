// coop/creatures/npc_pose_host.cpp -- HOST-side NPC transform egress.
//
// Owns the two host-only paths that READ live NPC actor transforms and push them
// onto the wire:
//   - TickPoseStream():            per-tick EntityPose batch (unreliable, ~sendHz)
//                                  so client mirrors MOVE between spawn + destroy.
//   - QueueConnectBroadcastForSlot: connect-edge EntitySpawn re-send (reliable) so
//                                  a fresh joiner mirrors NPCs that spawned before
//                                  it joined.
// Both iterate MirrorManager<Npc> with the same actor-bind + liveness guard and
// run on the game thread (net_pump::Tick asserts GT). Receiver-side mirror drive
// is npc_mirror.cpp; the destroy observer and lifecycle stay in npc_sync.cpp.

#include "coop/creatures/npc_pose_rest.h"  // a creature standing still is not streamed
#include "coop/creatures/npc_sync.h"
#include "creature_show_looks.h"  // HiddenOnHost

#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/npc.h"
#include "coop/creatures/kerfur_entity.h"  // scope A: GetOriginOffEidForEid -- carry the off->active retire eid
#include "coop/creatures/npc_world_enum.h" // DrainPendingExSpawns (EX_CallMath catch)
#include "coop/dev/erie_red.h"             // [dev] the Erie drill's red arms
#include "coop/dev/kerfur_census.h"        // [dev] kerfur_census=1: periodic HOST census (5-vs-6 measurement)
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/actors/creature_body.h"  // ReadMeshYaw -- a mesh that turns apart from the actor
#include "ue_wrap/actors/kerfur.h"  // HasSaveKey (savePersisted flag) + ReadKerfurState (mirror fidelity)
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"  // NormalizeAxis

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::npc_sync {
namespace {

namespace R = ue_wrap::reflection;

// The single host/mirror Npc set (same template singleton npc_sync.cpp +
// npc_mirror.cpp wrap; MirrorManager<Npc>::Instance() owns the storage).
using coop::element::NpcMirrors;   // canonical accessor (coop/element/mirror_managers.h)

}  // namespace

void QueueConnectBroadcastForSlot(int peerSlot) {
    // HOST-only: re-send EntitySpawn (class + CURRENT transform) for every already-spawned NPC
    // to the freshly-connected client `peerSlot`, so a joiner mirrors NPCs that spawned BEFORE it
    // joined. The client's npc_mirror::OnEntitySpawn materializes each; the
    // MirrorManager::Install is idempotent so a re-send to an already-mirroring peer is a no-op.
    auto* s = GetSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    if (peerSlot < 1) return;  // SendReliableToSlot range-validates the upper bound

    std::vector<coop::element::Npc*> elems;  // connect edge (cold) -- a per-call vector is fine
    NpcMirrors().Snapshot(elems);
    int sent = 0, unbound = 0, unread = 0;
    for (coop::element::Npc* el : elems) {
        if (!el) continue;
        void* actor = el->GetActor();
        // Skip elements with no bound actor / a GC-purged actor; a real game-spawned NPC binds in
        // POST.
        if (!actor || !el->HoldsLive(actor)) { ++unbound; continue; }
        // A row at the origin or at a zero facing would misplace the joiner's mirror: an NPC whose
        // location or rotation cannot be read is left out, named and counted. The read failing is a
        // dispatch that faulted, which the pose stream repeats every tick, so no later row could
        // place it either.
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        if (!ue_wrap::engine::TryGetActorLocation(actor, loc) || !ue_wrap::engine::TryGetActorRotation(actor, rot)) {
            UE_LOGW("npc-sync: connect-snapshot -- NPC eid=%u left out for slot %d, its location or rotation could "
                    "not be read", static_cast<unsigned>(el->GetId()), peerSlot);
            ++unread;
            continue;
        }
        coop::net::EntitySpawnPayload p{};
        const std::string& tn = el->GetTypeName();
        p.className.len = 0;
        for (size_t i = 0; i < tn.size() && i < 63; ++i)
            p.className.data[p.className.len++] = tn[i];
        p.elementId = static_cast<uint32_t>(el->GetId());
        const auto scl = ue_wrap::engine::GetActorScale3D(actor);  // mirror at true size
        p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
        p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
        p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
        // Mark save-persisted NPCs so the joiner ADOPTS its own local twin (class-match in
        // coop/npc_adoption) instead of spawning a duplicate. A non-None int_save Key == this NPC
        // is a save object both peers booted (the kerfur); a host-spawned transient enemy has no
        // key -> savePersisted=0 -> the receiver fresh-spawns a mirror. Only the PRESENCE of a key
        // is portable, never its value: the kerfur's key is minted RANDOM per load, so it differs
        // across peers and key-equality adoption cannot work.
        p.savePersisted = ue_wrap::kerfur::HasSaveKey(actor) ? 1 : 0;
        p.hostHidden = coop::creature_show_looks::HiddenOnHost(actor) ? 1 : 0;
        // Carry the off->active dup RETIRE key for a kerfur that was OFF at the blob instant and
        // the host turned ON in the join window. GetOriginOffEidForEid returns the host EID of the
        // off-prop it replaced (kInvalidId for an always-active kerfur), and the joiner retires its
        // stale local off-prop MIRROR bound at that EXACT eid (kerfur_reconcile). This rides the
        // npc EntitySpawn -- the channel that DOES reach the joiner -- rather than the
        // KerfurConvert reliable, which is pre-world-gated mid-join.
        const coop::element::ElementId offEid = coop::kerfur_entity::GetOriginOffEidForEid(el->GetId());
        p.retireOffEid = (offEid == coop::element::kInvalidId) ? 0u : static_cast<uint32_t>(offEid);
        if (s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::EntitySpawn, &p, sizeof(p))) {
            ++sent;
            coop::npc_pose_rest::Tell(p.elementId);
            // The third NPC spawn send: a joiner's snapshot carries a creature that spawned while no peer was ready,
            // and from here on what a lane says of it has a mirror to find. Called on a success only: a slot that
            // failed says nothing of the spawn the other slots were sent.
            coop::npc_sync::NotifyHostNpcSpawnSent(p.elementId, actor, tn.data(), tn.size(), true, peerSlot);
        }
    }
    UE_LOGI("npc-sync: connect-snapshot -- sent %d existing NPC(s) to slot %d (%zu Npc Element(s), %d unbound-skipped, "
            "%d unread-skipped)", sent, peerSlot, elems.size(), unbound, unread);
}

void TickPoseStream() {
    // HOST-only: read each live NPC's transform + CMC velocity each tick + publish ONE EntityPose
    // batch. Runs on the game thread from the net-pump tick; the batch is serialized once and
    // stamped per peer in session_streams.
    auto* s = GetSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    const bool connected = s->connected();

    // Wisp lane: enroll EX_CallMath-caught spawns queued since the last tick (the
    // Func-thunk fires PRE-Finish; by this tick FinishSpawningActor ran -> real transform).
    coop::npc_world_enum::DrainPendingExSpawns();

    // DIAGNOSTIC ([dev] kerfur_census=1): a periodic HOST kerfur census, so a live run can diff
    // host against client without a rebuild.
    coop::kerfur_census::Tick();

    // Reused scratch (no per-tick heap alloc): Snapshot() clears+fills elems; batch is cleared then
    // refilled in-place and handed to SetLocalNpcPoseBatch BY CONST-REF (it copies), so this static
    // keeps its buffer across ticks. Safe because TickPoseStream is game-thread-only.
    static std::vector<coop::element::Npc*> elems;
    NpcMirrors().Snapshot(elems);
    static std::vector<coop::net::EntityPoseSnapshot> batch;
    batch.clear();

    // More than kMaxNpcBatchEntries creatures tracked (the 32-wisp swarm): at most that many are READ in a tick, so
    // the host's reads stay bounded. The first one read moves on by the golden ratio of the list each tick, not by what
    // was read: the send and a client's take each keep the newest batch alone, so a client that takes every second or
    // third batch would get the same part of the crowd for ever from a plain rotation (the MTA far-sync shape), while
    // these places never fall into a cycle. One read and not due takes no entry; each one read and due fits the
    // datagram. No wire change.
    constexpr double kGoldenPart = 0.6180339887498949;
    static double s_place = 0.0;   // 0..1 of the list
    const size_t total = elems.size();
    size_t start = 0;
    if (total > static_cast<size_t>(coop::net::kMaxNpcBatchEntries)) {
        s_place += kGoldenPart;
        if (s_place >= 1.0) s_place -= 1.0;
        start = static_cast<size_t>(s_place * static_cast<double>(total)) % total;
    }

    size_t visited = 0;
    int read = 0;
    for (; visited < total && read < coop::net::kMaxNpcBatchEntries; ++visited) {
        coop::element::Npc* el = elems[(start + visited) % total];
        if (!el) continue;
        void* actor = el->GetActor();
        if (!actor) continue;  // never bound (POST pending): nothing to read
        // Nothing is read off a bound actor that is no longer live; its element is retired by its end of
        // play (npc_sync's handler), not here.
        if (!el->HoldsLive(actor)) continue;
        if (!connected) continue;  // no peers: no batch to build
        ++read;
        coop::net::EntityPoseSnapshot snap{};
        snap.elementId = static_cast<uint32_t>(el->GetId());
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        if (!ue_wrap::engine::TryGetActorLocation(actor, loc) || !ue_wrap::engine::TryGetActorRotation(actor, rot))
            continue;  // no pose this tick
        const auto vel = ue_wrap::engine::GetActorVelocity(actor);
        snap.x = loc.X; snap.y = loc.Y; snap.z = loc.Z;
        snap.yaw = ue_wrap::NormalizeAxis(rot.Yaw);
        snap.speed = std::sqrt(vel.X * vel.X + vel.Y * vel.Y);  // horizontal velocity magnitude
        snap.stateBits = ue_wrap::puppet::ReadCharacterIsFalling(actor) ? coop::net::kStateBitInAir : uint8_t{0};
        // Head-look: read the kerfur AnimBP's resolved `lookAt` WORLD target (the head/neck
        // FAnimNode_LookAt aim point). Only kerfur-family NPCs carry it (ReadKerfurLookAt is
        // class-gated -> false for non-kerfur NPCs); the bit tells the client when lookAt is valid.
        ue_wrap::FVector lookAt{};
        if (ue_wrap::puppet::ReadKerfurLookAt(actor, lookAt)) {
            snap.lookAtX = lookAt.X; snap.lookAtY = lookAt.Y; snap.lookAtZ = lookAt.Z;
            snap.stateBits |= coop::net::kEntityPoseBitHasLookAt;
            static bool s_loggedLook = false;
            if (!s_loggedLook) { s_loggedLook = true;
                UE_LOGI("npc-headlook: host streaming kerfur lookAt=(%.0f,%.0f,%.0f) eid=%u (first)",
                        lookAt.X, lookAt.Y, lookAt.Z, snap.elementId); }
        }
        // Body-facing: the kerfur actor BP aims the VISIBLE body (ACharacter::Mesh world yaw) at
        // the LOCAL player, decoupled from the actor root above. Read the resolved mesh world yaw
        // so the mirror reproduces the host's body facing (its actor tick is off -> it cannot
        // compute it).
        // A class whose graph turns its mesh apart from the root too (the fossil hound, the living Erie): the host's
        // copy turns it and a mirror never does.
        float bodyYaw = 0.f;
        if (ue_wrap::puppet::ReadKerfurBodyYaw(actor, bodyYaw) ||
            (el->MeshTurns() && !coop::dev::erie_red::Is(coop::dev::erie_red::Red::NoMeshTurn) &&
             ue_wrap::creature_body::ReadMeshYaw(actor, bodyYaw))) {
            snap.bodyYaw = ue_wrap::NormalizeAxis(bodyYaw);
            snap.stateBits |= coop::net::kEntityPoseBitHasBodyYaw;
            static bool s_loggedBody = false;
            if (!s_loggedBody) { s_loggedBody = true;
                UE_LOGI("npc-bodyfacing: host streaming bodyYaw=%.1f eid=%u (first)",
                        snap.bodyYaw, snap.elementId); }
        }
        // Host-authoritative kerfur command state: the parked mirror runs no AI (its graph is refused) so it cannot
        // pick its own command. Stream the host kerfur's State (enum_kerfurCommand -> AnimBP state machine) + face
        // index so the mirror's body animation matches. Class-gated (non-kerfur NPCs skip).
        uint8_t kState = 0, kFace = 0;
        if (ue_wrap::kerfur::ReadKerfurState(actor, kState, kFace)) {
            snap.kerfState = kState;
            snap.kerfFace  = kFace;
            snap.stateBits |= coop::net::kEntityPoseBitHasKerfurState;
        }
        // A creature standing still takes no entry.
        if (!coop::npc_pose_rest::Due(snap)) continue;
        batch.push_back(snap);
    }
    coop::npc_pose_rest::Trim(total);
    if (!connected) return;  // publish is peer-dependent
    if (visited < total) {
        static bool s_warnedTrunc = false;
        if (!s_warnedTrunc) { s_warnedTrunc = true;
            UE_LOGW("npc-pose: >%d NPCs tracked -- %zu not visited this tick: they are read in turns (a persistent "
                    "count this high may warrant multi-datagram batches)",
                    coop::net::kMaxNpcBatchEntries, total - visited); }
    }
    static bool s_loggedFirst = false;
    if (!batch.empty() && !s_loggedFirst) { s_loggedFirst = true;
        UE_LOGI("npc-pose: streaming %zu NPC(s) -> peers (first batch)", batch.size()); }
    s->SetLocalNpcPoseBatch(batch);  // by const-ref copy; our static `batch` keeps its buffer
}

}  // namespace coop::npc_sync
