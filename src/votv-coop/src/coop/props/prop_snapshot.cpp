// coop/props/prop_snapshot.cpp -- the host's prop snapshot to a joining peer: one slot at a time
// through Session::SendReliableToSlot (a second peer connecting mid-drain queues), chunked per
// tick, bracketed by SnapshotBegin and SnapshotComplete; plus the bracket-free incremental express
// for a prop adopted into tracking after the join. Interface: coop/props/prop_snapshot.h.

#include "coop/props/prop_snapshot.h"

#include "coop/config/config.h"  // ReadEnv, the dedupe-bypass drill
#include "coop/element/prop.h"
#include "coop/element/registry.h"
#include "coop/creatures/family_prop.h"  // AnnounceToSlot
#include "coop/creatures/kerfur_entity.h"  // IsKerfurActor; a kerfur's only signal is KerfurConvert
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/pile_look.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/named_child.h"  // the base computer's parts, the child actors that are props of the session
#include "coop/config/config_registry.h"  // [dev] hold_snapshot_sec, the held-bracket drill
#include "coop/session/join_beacon.h"  // a deferred or draining bracket says so, once a second
#include "coop/props/prop_wire_parity.h"  // PhysFlagsOf
#include "coop/props/prop_pry_sync.h"  // StampRow: a pried prop's row carries its joints
#include "coop/props/prop_lifecycle.h"
#include "coop/props/remote_prop.h"
#include "coop/save/join_window_baseline.h"  // TryGetPileXform / ClumpXform, the join snapshot's match key
#include "coop/props/trash_channel.h"  // ExpressClumpGeneration, behind a clump's row
#include "coop/net/snapshot_send_scope.h"  // SnapshotBegin and each drained prop pass the slot's join gate
#include "coop/props/snapshot_census.h"  // the per-class completeness census on SnapshotComplete
#include "coop/dev/eid_lifetime_trace.h"  // read-only: capture-eid vs wire-eid
#include "coop/dev/force_overdestroy_test.h"  // dev only: inject the over-destroy to prove the floor
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::prop_snapshot {
namespace {

namespace R = ue_wrap::reflection;
namespace PT = coop::prop_element_tracker;

// Atomic: SetSession runs off the game thread at boot (the loader thread), DrainChunk and
// TriggerForSlot on it.
std::atomic<coop::net::Session*> g_session_ptr{nullptr};

// The running drain's enumeration, game thread only. A candidate is an ELEMENT ID, not an actor:
// an entity re-skins mid-drain (a pile becomes a clump becomes a pile), so the actor the
// enumeration saw may be gone at the candidate's turn while the eid still names the entity. The
// drain resolves each eid to its element's current actor at its turn. MTA's SendMapInformation
// (CMapManager.cpp:195-297) does copy element pointers (CEntityAddPacket.h:29), but builds and
// serialises them in one synchronous call, so no element can die between; ours is time-sliced
// (snapshot_send_scope.h), hence the id.
std::vector<coop::element::ElementId> g_snapshotCandidates;
size_t g_snapshotCandidateIdx = 0;
// PropSpawns actually sent this drain (skips excluded); reported in SnapshotComplete.
uint32_t g_snapshotSentTotal = 0;
bool (*g_skipJoinEid)(uint32_t eid) = nullptr;   // dev seam, null by default
// Why a candidate that resolved to a live actor still sent no row; each is counted per drain and
// named in the completion line.
enum class Skip : uint8_t { kNone, kChildActor, kDevSkipChipPile, kNotLive, kPerPlayer, kNoIdentity, kUnread,
                            kCount };
constexpr const char* kSkipNames[static_cast<size_t>(Skip::kCount)] = {
    "none", "child_actor", "dev_skip_chippile", "not_live", "per_player", "no_identity", "unread"};
uint32_t g_snapshotSkipped[static_cast<size_t>(Skip::kCount)]{};
// Candidates whose element or actor was gone at their turn (the one expected drop), per drain.
uint32_t g_snapshotDropped = 0;
// The slot being drained (-1 = none) and the slots waiting their turn.
int g_currentTargetSlot = -1;
std::vector<int> g_pendingSlots;

// Slots whose bracket was deferred: the lanes are not configured yet, the registry does not yet
// express the host's current world, or the drill is holding it. DrainChunk retries each on a
// cadence; TriggerForSlot consumes, and may re-set, the flag. Game thread.
std::array<bool, coop::players::kMaxPeers> g_deferredSlots{};
uint64_t g_drainSeedGen = 0;  // SeedGeneration captured when the current drain started

// Slots whose last bracket closed: set only where a SnapshotComplete send succeeded, cleared by
// every path that opens a new bracket or abandons one (the trigger, a defer, a cancel, the session
// end). Read by IsBracketClosed. Game thread.
std::array<bool, coop::players::kMaxPeers> g_bracketClosed{};

// WHEN EACH DEFERRED SLOT IS TRIED AGAIN. The retry used to be a seed-generation bump, i.e. a
// WORLD TRANSITION -- and so did the other two paths that could reach a deferred slot. With the
// host settled and the joiner already world-ready, nothing re-armed the slot at all: the lanes
// finish configuring a few milliseconds later, the purge episode ends four seconds later, and
// neither of those bumps a generation. The joiner then sat on a healthy connection until the
// whole-join failsafe fired. One second, the beacon's own cadence, so every note that tells the
// joiner it is deferred is also an attempt to stop being deferred.
constexpr int64_t kDeferRetryMs = 1000;
int64_t g_deferRetryAtMs[coop::players::kMaxPeers]{};
// What each slot's last LOGGED defer said, so a retry that changes nothing does not reprint its
// reason every second; a defer whose reason changed, or a fresh one, still speaks.
enum class DeferReason : int { None = 0, LanesNotReady, DrillHold, RegistryIncoherent, MajorityDead };
DeferReason g_deferLogged[coop::players::kMaxPeers]{};

int64_t NowMsSteady_() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// The bracket of `peerSlot` closed: its SnapshotComplete is in the transport or the backlog.
// The close time goes to join_beacon, which keeps the joiner's wait alive while it drains.
void CloseBracket_(int peerSlot) {
    const int64_t now = NowMsSteady_();
    g_bracketClosed[peerSlot] = true;
    // The close time is join_beacon's to keep (its Draining owner accepts only link samples taken
    // after it); nothing here reads it, so it is pushed, not stored.
    coop::join_beacon::NoteBracketClosed(peerSlot, now);
}

// The bracket of `peerSlot` is open, abandoned or never was: the one clear of the closed state.
void OpenBracket_(int peerSlot) {
    g_bracketClosed[peerSlot] = false;
    coop::join_beacon::NoteBracketReset(peerSlot);
}

// The one defer: raise the flag, arm the next retry, and speak only when this slot's reason is
// new. Every site that refuses to bracket a slot goes through here.
void DeferSlot_(int peerSlot, DeferReason why, const char* what) {
    g_deferredSlots[peerSlot] = true;
    OpenBracket_(peerSlot);
    g_deferRetryAtMs[peerSlot] = NowMsSteady_() + kDeferRetryMs;
    if (g_deferLogged[peerSlot] == why) return;
    g_deferLogged[peerSlot] = why;
    UE_LOGW("snapshot: DEFERRING slot %d -- %s (retrying every %llds until it clears)",
            peerSlot, what, static_cast<long long>(kDeferRetryMs / 1000));
}

bool AnyDeferred_() {
    for (int s = 1; s < coop::players::kMaxPeers; ++s) {
        if (g_deferredSlots[s]) return true;
    }
    return false;
}

void ClearDrainState_();  // defined below (shared by completion/abort/backstop)

// 100 candidates per tick keeps the per-tick reflection cost well inside a frame; ~2,000 props
// drain over 20-30 ticks with no single-frame stall.
constexpr size_t kSnapshotChunkSize = 100;

// Enumerates the candidates from the element registry (a pointer copy under its mutex, not an
// array walk), sets the target slot and opens the bracket. The caller ensures no drain is in
// progress. Per-candidate liveness is re-checked in DrainChunk.
void StartEnumerationFor(int peerSlot) {
    g_currentTargetSlot = peerSlot;
    g_deferLogged[peerSlot] = DeferReason::None;  // it got through; a later defer is news again
    // The generation this drain expresses: TriggerForSlot dedupes a re-trigger of the same slot for
    // the same generation.
    g_drainSeedGen = PT::SeedGeneration();
    g_snapshotCandidates.clear();
    g_snapshotCandidateIdx = 0;
    int skippedDying = 0, skippedDead = 0;
    // The base computer's loose parts are named and enrolled for the joiner before the candidates are read.
    coop::named_child::NameForSession([](void* part) {
        PT::MarkPropElement(part, ue_wrap::prop::GetInteractableKeyString(part), R::ClassNameOf(part),
                            PT::EnrollSource::kExpressSeam);
    });
    // SnapshotActorsByType copies (actor, id, index) under the registry mutex; no Element is
    // dereferenced after it releases. Only the eid is kept: the actor is judged live now, for the
    // majority-dead guard, and resolved again from the eid at the candidate's turn.
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    const size_t trackedCount =
        coop::element::Registry::Get().SnapshotActorsByType(
            coop::element::ElementType::Prop, pairs);
    g_snapshotCandidates.reserve(trackedCount);
    for (const auto& pr : pairs) {
        if (!pr.actor) { ++skippedDead; continue; }
        // IsLiveByIndex: a mass purge does not fire K2_DestroyActor, so dying props linger in the
        // registry, and IsLive on the freed pointer faults. Only the GUObjectArray slot is read.
        if (!R::IsLiveByIndex(pr.actor, pr.internalIdx)) { ++skippedDying; continue; }
        g_snapshotCandidates.push_back(pr.id);
    }
    // A registry whose dying elements outnumber its live ones is mid-purge, not a live world: this
    // closes the window (up to 4 s) between a world transition and the reaper's next scan raising
    // the purge-episode flag. In steady gameplay dying is ~0 (normal destruction is evicted inline)
    // and a sublevel stream-out is small against the live world, so majority-dead only means a
    // transition.
    if (skippedDying > static_cast<int>(g_snapshotCandidates.size())) {
        char why[128];
        std::snprintf(why, sizeof(why),
                      "the registry is majority-dead (%d dying vs %zu live), so it is mid "
                      "world-transition, not a world to bracket",
                      skippedDying, g_snapshotCandidates.size());
        DeferSlot_(peerSlot, DeferReason::MajorityDead, why);
        ClearDrainState_();
        return;
    }
    UE_LOGI("snapshot: enumerated %zu live candidates for slot %d from element::Registry (%zu Prop Elements; %d dead, %d dying skipped); will drain %zu/tick",
            g_snapshotCandidates.size(), peerSlot, trackedCount, skippedDead, skippedDying, kSnapshotChunkSize);

    g_snapshotSentTotal = 0;
    std::fill(std::begin(g_snapshotSkipped), std::end(g_snapshotSkipped), 0u);
    g_snapshotDropped = 0;
    // SnapshotBegin carries the candidate count (the progress denominator) on the Default lane ahead
    // of the first PropSpawn; in-lane ordering keeps it first. Host only.
    if (auto* s = g_session_ptr.load(std::memory_order_acquire)) {
        coop::net::SnapshotBeginPayload b{};
        b.propTotal = static_cast<uint32_t>(g_snapshotCandidates.size());
        coop::net::SnapshotSendScope scope(peerSlot);  // the bracket opens ahead of the slot's held sends
        s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::SnapshotBegin, &b, sizeof(b));
    }
}

// The shared drain-state clear: the normal completion and the mid-drain world-transition abort
// (which must not send SnapshotComplete).
void ClearDrainState_() {
    g_snapshotCandidates.clear(); g_snapshotCandidates.shrink_to_fit();
    g_snapshotCandidateIdx = 0;
    g_currentTargetSlot = -1;
    g_snapshotSentTotal = 0;
    std::fill(std::begin(g_snapshotSkipped), std::end(g_snapshotSkipped), 0u);
    g_snapshotDropped = 0;
}

// Dequeues through TriggerForSlot until a drain starts or the queue empties: a not-ready slot is
// dropped, an incoherent-registry one defers, and the loop goes on, so one dead slot cannot stall
// the rest of the queue.
// [dev] hold_snapshot_sec: the one host-side wait no other drill can stage. A joiner with a
// healthy link and a loaded world, waiting on a bracket this host is holding, is the shape the
// failure dialog used to guess at; a knob that produces it on demand is what lets the joiner's
// answer be measured instead of argued. Per slot, steady-clock milliseconds; 0 = not held here.
// Its expiry needs no release of its own: the deferred-slot cadence retries every held slot once
// a second and brackets it the moment the hold lifts, by the same path a real defer takes.
int64_t g_drillHoldUntilMs[coop::players::kMaxPeers]{};

// True while the drill is holding this slot's bracket; arms the deadline on the first ask.
bool DrillHoldsSlot_(int peerSlot) {
    // Resolved once: ResolveInt reads the ini from disk on every call, and with the retry on a
    // cadence this is now asked once a second per deferred slot rather than once per trigger.
    static const long sHoldSec =
        coop::config::ResolveInt(coop::config_registry::rows::hold_snapshot_sec);
    if (sHoldSec <= 0) return false;
    const int64_t now = NowMsSteady_();
    if (g_drillHoldUntilMs[peerSlot] == 0)
        g_drillHoldUntilMs[peerSlot] = now + static_cast<int64_t>(sHoldSec) * 1000;
    if (now < g_drillHoldUntilMs[peerSlot]) return true;
    g_drillHoldUntilMs[peerSlot] = 0;
    return false;
}

// Is a snapshot for `peerSlot` still to come behind the running drain: queued, or deferred for a retry.
bool QueuedBehind_(int peerSlot) {
    if (peerSlot < 1 || peerSlot >= coop::players::kMaxPeers) return false;
    return g_deferredSlots[peerSlot] ||
           std::find(g_pendingSlots.begin(), g_pendingSlots.end(), peerSlot) != g_pendingSlots.end();
}

void DequeuePending_() {
    while (g_currentTargetSlot == -1 && !g_pendingSlots.empty()) {
        const int next = g_pendingSlots.front();
        g_pendingSlots.erase(g_pendingSlots.begin());
        TriggerForSlot(next);
    }
}

void CompleteDrainForCurrentSlot(coop::net::Session* s) {
    if (s && g_currentTargetSlot >= 1) {
        coop::net::SnapshotEndPayload e{};
        e.propSent = g_snapshotSentTotal;
        // SnapshotComplete closes the bracket as the last message of the snapshot, so the joiner lifts
        // its cover only once the whole stream landed. Its tail is the per-class completeness
        // census, an independent GUObjectArray count of live chipPiles (not the registry
        // enumeration); the joiner's sweep keeps a class it claimed fewer of than the host
        // reported. No new ReliableKind: the receiver reads the payload, then the optional tail.
        std::vector<uint8_t> buf(sizeof(e));
        std::memcpy(buf.data(), &e, sizeof(e));
        std::vector<uint8_t> tail;
        const int budget = coop::net::kMaxReliablePayload - static_cast<int>(sizeof(e));
        coop::snapshot_census::BuildHostTail(tail, budget);
        buf.insert(buf.end(), tail.begin(), tail.end());
        // Sent outside any scope, so the slot's join gate holds it last in the queue; closing the gate
        // puts the queue on the lane, and the wire order is Begin, the spawns, the held sends, Complete:
        // the joiner's cover lifts on a world that already holds its seeds. The close comes before
        // CloseBracket_, whose latch reads the flushed queue (join_beacon). The gate lives as long as
        // the slot's snapshots: a drain queued or deferred behind this one keeps it open for its own
        // Complete, and a failed Complete send closes it too, since no later drain would.
        const bool sent = s->SendReliableToSlot(g_currentTargetSlot,
                                                coop::net::ReliableKind::SnapshotComplete,
                                                buf.data(), static_cast<int>(buf.size()));
        if (!QueuedBehind_(g_currentTargetSlot)) s->CloseJoinGate(g_currentTargetSlot);
        if (sent) CloseBracket_(g_currentTargetSlot);
        // The creatures on the prop lanes have their rows out: their event counts and looks follow them.
        coop::family_prop::AnnounceToSlot(g_currentTargetSlot);
    }
    // Every candidate is accounted for: sent, skipped for a named reason, or dropped as gone.
    uint32_t skippedTotal = 0;
    char skipDetail[160] = "";
    size_t skipLen = 0;
    for (size_t r = 0; r < static_cast<size_t>(Skip::kCount); ++r) {
        if (g_snapshotSkipped[r] == 0) continue;
        skippedTotal += g_snapshotSkipped[r];
        const int w = std::snprintf(skipDetail + skipLen, sizeof(skipDetail) - skipLen, "%s%s=%u",
                                    skipLen ? ", " : "", kSkipNames[r], g_snapshotSkipped[r]);
        if (w > 0 && skipLen + static_cast<size_t>(w) < sizeof(skipDetail)) skipLen += static_cast<size_t>(w);
    }
    UE_LOGI("snapshot: drain complete for slot %d (%zu candidates: %u sent, %u skipped (%s), %u dropped (gone))",
            g_currentTargetSlot, g_snapshotCandidates.size(), g_snapshotSentTotal, skippedTotal,
            skipLen ? skipDetail : "none", g_snapshotDropped);
    coop::dev::eid_lifetime_trace::EmitVerdict();  // read-only: capture-eid vs wire-eid verdict
    ClearDrainState_();
    // The next pending slot re-enumerates: the world may have changed since this drain started.
    DequeuePending_();
}

// The one PropSpawnPayload builder, shared by the bracketed drain and the incremental express.
// False when the actor is not expressible: null, dead, a child actor, per-player,
// or keyless and not a chipPile; `why`, when given, names which (Skip). internalIdx >= 0 re-checks
// liveness by index; < 0 means the caller confirmed it. A keyless chipPile keeps key.len 0, so the
// receiver takes the eid-only lane.
bool BuildPropSpawnPayload_(void* obj, coop::element::ElementId eid, int32_t internalIdx,
                            coop::net::PropSpawnPayload& p, int matchSlot, Skip* why = nullptr) {
    const auto skip = [why](Skip reason) {
        if (why) *why = reason;
        return false;
    };
    if (!obj) return skip(Skip::kNotLive);
    // A child actor (a kerfur's eye cam) is never expressed: without MarkPropElement it would go
    // out as a keyed payload with elementId 0 and re-create a floating mirror the gated destroy
    // seam never tears down. The base computer's named parts are expressed (coop/props/named_child).
    if (coop::named_child::Excluded(obj)) return skip(Skip::kChildActor);
    // Dev only, ini-gated: skipping chipPile expression leaves the joiner's natives unclaimed, so
    // its sweep would doom them en masse and the completeness floor must keep them. A no-op without
    // the ini key.
    if (coop::dev::force_overdestroy_test::HostSkipChipPileExpression() && ue_wrap::prop::IsChipPile(obj)) {
        return skip(Skip::kDevSkipChipPile);
    }
    // By index: a candidate purged since enumeration is rejected without touching freed memory.
    if (internalIdx >= 0 && !R::IsLiveByIndex(obj, internalIdx)) return skip(Skip::kNotLive);
    const std::wstring cls = R::ClassNameOf(obj);
    // The same per-player skip as the Init observer: a per-player prop never crosses the wire.
    if (coop::prop_lifecycle::IsPerPlayerPropClass(cls)) return skip(Skip::kPerPlayer);
    p.className.len = 0;
    for (size_t j = 0; j < cls.size() && j < 63; ++j) {
        p.className.data[p.className.len++] = static_cast<char>(cls[j]);
    }
    const std::wstring keyStr = ue_wrap::prop::GetInteractableKeyString(obj);
    if (keyStr.empty() || keyStr == L"None") {
        // A keyless trash actor is expressible, in either resting form: its cross-peer identity is
        // the eid, and the receiver's eid-only lane binds or spawns it. Anything else keyless has
        // no stable identity, matching the client sweep's universe test.
        if (!ue_wrap::prop::IsTrashActor(obj) ||
            eid == coop::element::kInvalidId || eid == 0) {
            return skip(Skip::kNoIdentity);
        }
        // key.len stays 0: the eid-only lane.
    } else {
        p.key.len = 0;
        for (size_t j = 0; j < keyStr.size() && j < 31; ++j) {
            p.key.data[p.key.len++] = static_cast<char>(keyStr[j]);
        }
    }
    // Read-only trace: the wire eid against the eid recorded at save capture; a no-op unless
    // enabled.
    coop::dev::eid_lifetime_trace::CheckWireEid(obj, static_cast<uint32_t>(eid));
    // The actor's rotation. A chip pile shows a child mesh the game turns and scales at random on
    // every construction; that draw rides beside it as the pile's look (coop/props/pile_look.h),
    // absent for everything else. An unread transform is no row: a row at the origin or facing
    // nowhere would move the joiner's copy there.
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!ue_wrap::engine::TryGetActorLocation(obj, loc) || !ue_wrap::engine::TryGetActorRotation(obj, rot)) {
        return skip(Skip::kUnread);
    }
    p.look = coop::pile_look::Capture(obj);
    p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
    p.rotPitch = ue_wrap::NormalizeAxis(rot.Pitch);
    p.rotYaw   = ue_wrap::NormalizeAxis(rot.Yaw);
    p.rotRoll  = ue_wrap::NormalizeAxis(rot.Roll);
    // The real scale, part of the saved transform single-player restores.
    const auto scl = ue_wrap::engine::GetActorScale3D(obj);
    p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
    // kSimulatePhysics only for an Aprop_C that is positively awake (not static, frozen or asleep,
    // and its root body not at rest): without it a receiver moves its own copy with simulation off.
    // The copy then simulates unless static, frozen or asleep by its flag (prop_wire_parity); a
    // non-Aprop_C interactable sends no flags. The raw Static, frozen, sleep and removeWOrespawn
    // bits and the list_props Name go too, so the receiver's init builds the real prop (mesh, mass,
    // collision), not the CDO cube.
    p.physFlags = 0;
    p.pryMask = 0;
    p.propName.len = 0;
    if (ue_wrap::prop::IsDescendantOfProp(obj)) {
        p.physFlags = coop::prop_wire_parity::PhysFlagsOf(obj);
        coop::prop_pry_sync::StampRow(obj, p.physFlags, p.pryMask);  // a prop the host has pried: its joints so far
        const std::wstring nm = ue_wrap::prop::GetPropNameString(obj);
        for (size_t j = 0; j < nm.size() && j < 31; ++j) {
            p.propName.data[p.propName.len++] = static_cast<char>(nm[j]);
        }
    }
    p.initLinVelX = p.initLinVelY = p.initLinVelZ = 0.f;
    p.initAngVelX = p.initAngVelY = p.initAngVelZ = 0.f;
    // The trash variant; GetChipType is 0 for a class without the property.
    p.chipType = ue_wrap::prop::GetChipType(obj);
    p.elementId = (eid == coop::element::kInvalidId) ? 0u : eid;
    // For a trash actor in a join snapshot (matchSlot is the joiner), the key the joiner's native
    // sits at. It is the capture's alone, from the pile map or the clump map (an eid sits in exactly
    // one of them), so its key AND form are the save's, and this row is the key's one carrier: no
    // convert repeats it. The entity may have left that form since; the receiver's formMoved path
    // then keys the native as saved. The incremental express passes -1 (no twin on the client); no map
    // entry, no stamp, and the receiver falls back to the live pose.
    p.hasMatchPos = coop::net::match_form::kNone;
    if (matchSlot >= 1 && p.elementId != 0 && ue_wrap::prop::IsTrashActor(obj)) {
        ue_wrap::FVector sv;
        if (coop::join_window_baseline::TryGetPileXform(matchSlot, p.elementId, sv)) {
            p.matchX = sv.X; p.matchY = sv.Y; p.matchZ = sv.Z;
            p.hasMatchPos = coop::net::match_form::kPile;
        } else if (coop::join_window_baseline::TryGetClumpXform(matchSlot, p.elementId, sv)) {
            p.matchX = sv.X; p.matchY = sv.Y; p.matchZ = sv.Z;
            p.hasMatchPos = coop::net::match_form::kClump;
        }
    }
    return true;
}

}  // namespace

bool SendPropBirthToSlot(void* actor, int slot) {
    auto* s = g_session_ptr.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return false;
    if (slot < 1 || slot >= coop::players::kMaxPeers) return false;
    if (!actor || !R::IsLive(actor)) return false;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    // A pile gets its save-time match key only when the slot is the join drain's target; any other slot is a
    // re-send to a peer already in the world, whose twin the row has no use to match.
    coop::net::PropSpawnPayload p{};
    Skip why = Skip::kNone;
    if (!BuildPropSpawnPayload_(actor, eid, -1, p, slot == g_currentTargetSlot ? slot : -1, &why)) {
        // Counted in the completion line of the drain that is running for this slot, and only there.
        if (slot == g_currentTargetSlot) ++g_snapshotSkipped[static_cast<size_t>(why)];
        // A failed read is a dispatch that faulted, which a retry repeats: the row is left out, named here.
        if (why == Skip::kUnread)
            UE_LOGW("snapshot: row for eid=%u (%p) left out for slot %d -- its location or rotation could not be read",
                    static_cast<unsigned>(eid), actor, slot);
        return false;
    }
    // The drained prop is the snapshot's own send, so its spawn, clump generation and save record
    // pass the slot's join gate; the sends the gate holds join the lane after the last of these.
    coop::net::SnapshotSendScope scope(slot);
    // To the one slot: the other peers got these props from their own drain.
    const bool taken = s->SendReliableToSlot(slot, coop::net::ReliableKind::PropSpawn, &p, sizeof(p));
    // A clump's row says what the actor is; its carry generation rides behind it, on the same
    // lane, or the joiner holds every pose of it for good.
    // [dev] clump_snapshot_gen_off, the red of the clump drill's mid_join arm, leaves the generation out.
    static const bool genOff = coop::config::ResolveFlag(coop::config_registry::rows::clump_snapshot_gen_off);
    if (ue_wrap::prop::IsGarbageClump(actor) && !genOff)
        coop::trash_channel::ExpressClumpGeneration(*s, eid, actor, slot);
    // The prop's own save record to the same slot, behind its spawn row: a prop whose state
    // changed after the transferred save was written is not in that save.
    coop::prop_save_data::PublishWithSpawn(s, actor, p.key, slot);
    return taken;
}

void SetSession(coop::net::Session* session) {
    g_session_ptr.store(session, std::memory_order_release);
}

void TriggerForSlot(int peerSlot) {
    auto* s = g_session_ptr.load(std::memory_order_acquire);
    if (!s) return;
    if (s->role() != coop::net::Role::Host) {
        UE_LOGI("snapshot: not host -- skipping TriggerForSlot(slot=%d)", peerSlot);
        return;
    }
    if (peerSlot < 1 || peerSlot >= coop::players::kMaxPeers) {
        UE_LOGW("snapshot: TriggerForSlot peerSlot=%d out of [1..%u)",
                peerSlot, static_cast<unsigned>(coop::players::kMaxPeers));
        return;
    }
    // The deferred flag is consumed here; the gates below re-set it through DeferSlot_, which
    // re-arms the retry and decides whether the reason is worth printing again.
    g_deferredSlots[peerSlot] = false;
    OpenBracket_(peerSlot);
    // IsSlotReady, not IsSlotConnected: the connection handle exists a few ms before the lanes are
    // configured, and a drain triggered in that window queues ~1,700 PropSpawns on the
    // lane 0 instead of the Default lane.
    if (!s->IsSlotReady(peerSlot)) {
        DeferSlot_(peerSlot, DeferReason::LanesNotReady, "its lanes are not configured yet");
        return;
    }
    if (DrillHoldsSlot_(peerSlot)) {
        DeferSlot_(peerSlot, DeferReason::DrillHold, "[dev] hold_snapshot_sec is holding its bracket");
        return;
    }
    // A bracket is a destructive contract (the client destroys every unclaimed in-universe local at
    // SnapshotComplete), so it may only be built from a registry that expresses the host's current
    // world. Any of three signals defers: the boot seed never ran; the stamped UWorld was purged (a
    // real world swap); the reaper detected a mass purge and the registry is draining a dead world.
    // The third is needed beside the stamp: a save load can leave the stamped UWorld alive while
    // the registry is majority-dead, and the stamp alone once let a client sweep its world against
    // an 88-prop bracket. A fourth, enumerate-time backstop sits in StartEnumerationFor. MTA has
    // this invariant for free from its synchronous entity tree (CMapManager::SendMapInformation).
    if (!PT::HasSeededOnce() || !PT::IsRegistrySeededForCurrentWorld() ||
        PT::InPurgeEpisode()) {
        DeferSlot_(peerSlot, DeferReason::RegistryIncoherent,
                   "the registry does not express the current world (a transition is in progress)");
        return;
    }
    if (g_currentTargetSlot != -1) {
        // A re-trigger of the slot being drained now, for the same generation, is covered by the
        // in-flight bracket; queueing it would send a duplicate bracket. The env bypass is a drill:
        // it must turn the zero-duplicate-brackets check red.
        static const bool sDedupBypass =
            !coop::config::ReadEnv("VOTVCOOP_SNAPSHOT_DEDUP_BYPASS").empty();
        if (!sDedupBypass &&
            peerSlot == g_currentTargetSlot && g_drainSeedGen == PT::SeedGeneration()) {
            return;
        }
        // Another drain is in flight: queue this slot, once.
        if (std::find(g_pendingSlots.begin(), g_pendingSlots.end(), peerSlot) ==
                g_pendingSlots.end()) {
            g_pendingSlots.push_back(peerSlot);
            UE_LOGI("snapshot: drain busy on slot %d -- queueing slot %d (depth=%zu)",
                    g_currentTargetSlot, peerSlot, g_pendingSlots.size());
        }
        return;
    }
    StartEnumerationFor(peerSlot);
}

void DrainChunk() {
    // The deferred-slot retry, once a second per slot: TriggerForSlot re-defers if the world is
    // still not one to bracket. Before the no-drain early-out (the only per-tick call site); idle
    // cost is a scan of the flags.
    if (AnyDeferred_()) {
        // A deferred slot is the one host-side wait no message covered: the joiner has a world, the
        // link is healthy, and the bracket it is waiting for is being held here. Say so every pass,
        // so the wait is a wait and not a silence.
        const int64_t now = NowMsSteady_();
        for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
            if (!g_deferredSlots[slot]) continue;
            coop::join_beacon::NotePhase(slot, coop::net::HostJoinPhase::SnapshotDeferred, 0, 0);
            // And the retry itself, on the same second: TriggerForSlot re-reads every gate and
            // either brackets the slot or defers it again with a fresh deadline. It consumes and
            // may re-set the flag, so the loop must not assume either.
            if (now >= g_deferRetryAtMs[slot]) TriggerForSlot(slot);
        }
    }
    if (g_currentTargetSlot == -1) return;
    auto* s = g_session_ptr.load(std::memory_order_acquire);
    if (!s) return;
    // A target that disconnected mid-drain aborts now, or every remaining candidate pays its
    // reflection reads to send into a closed connection.
    if (!s->IsSlotConnected(g_currentTargetSlot)) {
        UE_LOGI("snapshot: target slot %d disconnected mid-drain -- aborting (sent %zu/%zu)",
                g_currentTargetSlot, g_snapshotCandidateIdx, g_snapshotCandidates.size());
        CancelForSlot(g_currentTargetSlot);
        return;
    }
    // The host travelled mid-drain: every remaining candidate is dying, and the per-candidate
    // liveness check would rush the bracket to a SnapshotComplete with partial claims, a mass
    // destroy on the client. Abort without SnapshotComplete (the sweep fires only on Complete; the
    // re-bracket's Begin clears and re-arms the claim set) and defer the slot for the post-re-seed
    // bracket.
    if (!PT::IsRegistrySeededForCurrentWorld() || PT::InPurgeEpisode()) {
        UE_LOGW("snapshot: world transition mid-drain (slot %d, %u sent) -- aborting WITHOUT SnapshotComplete; slot deferred",
                g_currentTargetSlot, g_snapshotSentTotal);
        DeferSlot_(g_currentTargetSlot, DeferReason::RegistryIncoherent,
                   "the host travelled mid-drain");
        ClearDrainState_();
        DequeuePending_();
        return;
    }
    // Nothing left (or nothing at all) completes now, so the bracket closes and the queue advances;
    // an empty world once pinned the target slot forever.
    if (g_snapshotCandidateIdx >= g_snapshotCandidates.size()) {
        CompleteDrainForCurrentSlot(s);
        return;
    }
    coop::join_beacon::NotePhase(g_currentTargetSlot, coop::net::HostJoinPhase::StreamingSnapshot,
                                 g_snapshotSentTotal,
                                 static_cast<uint32_t>(g_snapshotCandidates.size()));
    // (std::min) parenthesised against windows.h's macro.
    const size_t limit = (std::min)(g_snapshotCandidateIdx + kSnapshotChunkSize,
                                    g_snapshotCandidates.size());
    int sent = 0;
    for (; g_snapshotCandidateIdx < limit; ++g_snapshotCandidateIdx) {
        const coop::element::ElementId eid = g_snapshotCandidates[g_snapshotCandidateIdx];
        // The eid's CURRENT actor: an entity that re-skinned since the enumeration (a pile that
        // became a clump) is the same candidate in its new form, and its row is built from the
        // actor as it is now. Liveness is re-validated by the element's cached index (a purge since
        // enumeration); once it passes, the UFunction reads below are safe, since the GC purge runs
        // on the game thread and cannot interleave mid-tick. Ids recycle: an eid freed since the
        // enumeration can name an element of another type now, and that is gone too, as the old
        // enumeration by type guaranteed.
        const coop::element::Element* el = coop::element::Registry::Get().Get(eid);
        void* obj = (el && el->GetType() == coop::element::ElementType::Prop) ? el->LiveActor() : nullptr;
        if (!obj) {
            // The one expected drop: the entity is gone, not replaced.
            if (++g_snapshotDropped == 1 || g_snapshotDropped % 100 == 0)
                UE_LOGI("snapshot: eid=%u gone at its turn -- dropped (#%u)", static_cast<unsigned>(eid),
                        g_snapshotDropped);
            continue;
        }
        // [dev] the act drill's join red names rows to leave out; one null test per candidate of a join drain.
        if (g_skipJoinEid && g_skipJoinEid(eid)) continue;
        // The target slot makes this the join drain; a row left out is counted and named there.
        if (!SendPropBirthToSlot(obj, g_currentTargetSlot)) continue;
        ++sent;
    }
    g_snapshotSentTotal += static_cast<uint32_t>(sent);
    if (g_snapshotCandidateIdx >= g_snapshotCandidates.size()) {
        CompleteDrainForCurrentSlot(s);  // SnapshotComplete, clear, dequeue the next
    } else {
        UE_LOGI("snapshot: drained chunk for slot %d -- this tick=%d, processed %zu/%zu",
                g_currentTargetSlot, sent, g_snapshotCandidateIdx, g_snapshotCandidates.size());
    }
}

// One additive PropSpawn for `actor` to every ready peer, with no bracket, so the client's
// divergence sweep is not re-armed (MTA's CEntityAddPacket shape). A peer that also enumerates
// this prop in its own in-flight drain dedupes it in RegisterPropMirror. `s` is host-validated and
// `actor` live, by the caller. kindTag is a log prefix. True when the PropSpawn was sent.
static bool BroadcastIncrementalPropSpawn_(coop::net::Session* s, void* actor, const char* kindTag) {
    // The eid was minted by the seed walk that yielded this actor.
    const coop::element::ElementId eid = PT::GetPropElementIdForActor(actor);
    coop::net::PropSpawnPayload p{};
    // -1 and -1: liveness confirmed by the caller, and a mid-game express has no save-loaded twin
    // to stamp a match key for.
    Skip why = Skip::kNone;
    if (!BuildPropSpawnPayload_(actor, eid, -1, p, -1, &why)) {   // not expressible
        if (why == Skip::kUnread)
            UE_LOGW("snapshot: incremental PropSpawn for %sprop %p (eid=%u) not sent -- its location or rotation "
                    "could not be read",
                    kindTag, actor, static_cast<unsigned>(eid));
        return false;
    }
    const bool sent = s->SendPropSpawn(p);
    coop::family_prop::Announced(eid, actor, sent, -1);  // a creature on the prop lanes; no-op for every other prop
    if (ue_wrap::prop::IsGarbageClump(actor))
        coop::trash_channel::ExpressClumpGeneration(*s, eid, actor, /*slot=*/-1);  // every ready peer
    coop::prop_save_data::PublishWithSpawn(s, actor, p.key);
    UE_LOGI("snapshot: incremental PropSpawn for runtime-adopted %sprop %p (eid=%u, key='%.*s') "
            "-- bracket-free additive add (MTA CEntityAddPacket; no sweep re-arm)",
            kindTag, actor, p.elementId, static_cast<int>(p.key.len), p.key.data);
    return true;
}

bool ExpressWouldBroadcast() {
    auto* s = g_session_ptr.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

bool ExpressIncrementalSpawn(void* actor) {
    auto* s = g_session_ptr.load(std::memory_order_acquire);
    // Only the host broadcasts world spawns; a client's re-seed still runs but never broadcasts,
    // and its runtime spawns route through the host.
    if (!s || s->role() != coop::net::Role::Host) return false;
    if (!actor || !R::IsLive(actor)) return false;
    // A kerfur's only steady-state wire signal is KerfurConvert: re-expressing a converted kerfur
    // prop here with its real key dupes it on a client fuzzy miss. A kerfur off-prop no convert
    // delivered (the join-window registration race) goes through ExpressIncrementalKerfurOffProp
    // instead, from the same re-seed loop.
    if (coop::kerfur_entity::IsKerfurActor(actor)) return false;
    return BroadcastIncrementalPropSpawn_(s, actor, /*kindTag=*/"");
}

void ExpressIncrementalKerfurOffProp(void* actor) {
    auto* s = g_session_ptr.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    if (!actor || !R::IsLive(actor)) return;
    // Only kerfur actors are routed here, and a re-seed-new kerfur is always the off-prop form (the
    // re-seed adopts keyed props, never the active NPC).
    if (!coop::kerfur_entity::IsKerfurActor(actor)) return;
    // Only an un-converted off-prop is delivered here. A converted one has a KerfurId bound to its
    // eid and KerfurConvert owns it; the MarkKnownKeyedProp discriminator keeps it out of the
    // re-seed-new set, so a KerfurId-bound eid here is a regression. The kerfur-delivery autotest
    // requires zero of this WARN.
    {
        const coop::element::ElementId checkEid = PT::GetPropElementIdForActor(actor);
        if (coop::kerfur_entity::GetKerfurIdForEid(checkEid) != coop::element::kInvalidId) {
            UE_LOGW("prop_snapshot: kerfur-off deliver-missing owner SKIPPED a convert-owned kerfur eid=%u "
                    "(KerfurId-bound -> KerfurConvert owns it) -- OWNER BOUNDARY violation (a converted off-prop "
                    "leaked into the re-seed-NEW set; the MarkKnownKeyedProp discriminator regressed)",
                    static_cast<uint32_t>(checkEid));
            return;
        }
    }
    // The deliver-missing owner. A kerfur off-prop no KerfurConvert carried has no other channel:
    // the generic express skips kerfurs, and a conversion's successor has its spawn held back by its
    // capture. The verb's return converges every conversion, of an enrolled kerfur or not, and
    // registers the new prop as known, so what arrives here is a successor its converge could not
    // bind (a prop with no key), un-converted and never double-delivered. Dupe-safe in every
    // ordering: the client applies it through kerfur_prop_adoption::Arm, which no-ops an
    // already-bound eid, and the wire eid is the host's Prop element eid, so a later KerfurConvert
    // for the same actor dedupes by it. KerfurConvert stays primary; this owner must not become a
    // steady-state channel without a periodic reconcile behind it.
    BroadcastIncrementalPropSpawn_(s, actor, /*kindTag=*/"kerfur-off ");
}

void DeliverLateRegisteredProps(const std::vector<void*>& lateProps) {
    // The host-side late-registration owner: the steady-world re-seed hands over every prop it
    // newly adopted into tracking, one no fast channel (the snapshot, the Init express,
    // KerfurConvert) had delivered; each goes out once, and the client's idempotent apply absorbs
    // any overlap. So on the join edge correctness no longer depends on which channel caught a
    // window mutation. A generic prop takes the incremental PropSpawn; a kerfur off-prop the
    // deferred-adoption path.
    for (void* a : lateProps) {
        if (coop::kerfur_entity::IsKerfurActor(a)) ExpressIncrementalKerfurOffProp(a);
        else                                       ExpressIncrementalSpawn(a);
    }
}

void CancelForSlot(int peerSlot) {
    // A slot that disconnects while deferred is not retried; cleared before the in-progress check.
    if (peerSlot >= 1 && peerSlot < coop::players::kMaxPeers) {
        g_deferredSlots[peerSlot] = false;
        OpenBracket_(peerSlot);
        g_deferRetryAtMs[peerSlot] = 0;
        g_deferLogged[peerSlot] = DeferReason::None;
        g_drillHoldUntilMs[peerSlot] = 0;  // a recycled slot is not still being held
    }
    // Out of the pending queue (queued, then disconnected before its turn).
    g_pendingSlots.erase(
        std::remove(g_pendingSlots.begin(), g_pendingSlots.end(), peerSlot),
        g_pendingSlots.end());
    // The in-progress target aborts and the next slot dequeues.
    if (g_currentTargetSlot != peerSlot) return;
    ClearDrainState_();
    DequeuePending_();
}

size_t OnDisconnect() {
    size_t pending = 0;
    if (!g_snapshotCandidates.empty()) {
        pending = g_snapshotCandidates.size() - g_snapshotCandidateIdx;
    }
    ClearDrainState_();
    g_pendingSlots.clear();
    g_pendingSlots.shrink_to_fit();
    // No deferred slot survives into the next session, and no closed bracket either.
    g_deferredSlots.fill(false);
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        OpenBracket_(slot);
        g_deferRetryAtMs[slot] = 0;
        g_deferLogged[slot] = DeferReason::None;
        g_drillHoldUntilMs[slot] = 0;  // no session inherits the previous one's hold deadline
    }
    g_drainSeedGen = 0;
    return pending;
}

bool IsBracketClosed(int peerSlot) {
    return peerSlot >= 1 && peerSlot < coop::players::kMaxPeers && g_bracketClosed[peerSlot];
}

bool HasSnapshotFor(int peerSlot) {
    return peerSlot >= 1 && peerSlot < coop::players::kMaxPeers &&
           (g_currentTargetSlot == peerSlot || QueuedBehind_(peerSlot));
}

namespace dev {
void SetSkipJoinEid(bool (*skip)(uint32_t eid)) { g_skipJoinEid = skip; }
}  // namespace dev

}  // namespace coop::prop_snapshot
