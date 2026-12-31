// coop/props/prop_element_tracker.h -- per-actor lifecycle bookkeeping for keyed interactables (the
// Aprop_C, chipPile, clump and trashBitsPile families): three maintained sets keyed by actor, each entry holding
// the actor's SlotId so that a dead actor's mark is never the one of a new prop born at its address. The
// ProcessedInit set dedupes an Init POST that fires twice through a BP Super call (cap 16384). The
// KnownKeyedProps set is the live-actor set, seeded once by a GUObjectArray walk and maintained by
// the Init POST (insert) and the K2_DestroyActor PRE (evict). The Prop element shadow gives each
// known actor a coop::element::Prop owned by the shared MirrorManager<Prop>, the same manager the
// wire mirrors live in; the actor-to-eid reverse is the unified Registry reverse, and
// GetPropElementIdForActor answers for locals only (a mirror reads kInvalidId). MarkPropElement
// installs the element into the manager (its dtor frees the id and clears the reverse);
// UnmarkKnownKeyedProp takes it out under the lock and lets the dtor run outside it (the Registry
// mutex is acquired by FreeId). The module caches its own Session pointer so the role is read
// inside the same locked block as the idempotency check.

#pragma once

#include "coop/element/element.h"
#include "ue_wrap/core/types.h"  // ue_wrap::FVector

#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::net { class Session; }

namespace coop::prop_element_tracker {

// Caches the session pointer; prop_lifecycle's Install and SetSession call it, so
// the in-lock role read in MarkPropElement and the seed has a live pointer.
void SetSession(coop::net::Session* session);

// The role off the cached session, for the identity-authority branches; with no session both are
// false and neither branch fires.
bool SessionIsHost();
bool SessionIsClient();

// The ProcessedInit dedupe. A mark reads as set only for the object it was made for.
void MarkProcessedInit(void* actor);
// With a SlotId the caller holds; `actor` is not read (the reaper's self-test marks an address that is no object).
void MarkProcessedInit(void* actor, ue_wrap::reflection::SlotId slot);
bool HasProcessedInit(void* actor);
void UnmarkProcessedInit(void* actor);
// Only the mark holding `slot`, for a caller with a dead actor's address: a successor there keeps its own.
void UnmarkProcessedInit(void* actor, ue_wrap::reflection::SlotId slot);

// Clears the set and resets the overflow-logged latch; returns the count dropped.
size_t ClearProcessedInit();

// The KnownKeyedProps set.
void MarkKnownKeyedProp(void* actor);
void MarkKnownKeyedProp(void* actor, ue_wrap::reflection::SlotId slot);  // `actor` is not read

// Drains the known set and the Prop element shadow together: the element is extracted under the
// lock and its destructor runs after the release, so the Registry mutex is never taken inside this
// one.
void UnmarkKnownKeyedProp(void* actor);
// The same for a dead actor's address: the marks, the tracked key and the element of the object `slot` names, no other's.
void UnmarkKnownKeyedProp(void* actor, ue_wrap::reflection::SlotId slot);

// The Prop element shadow: a Prop element for `actor`, idempotent, allocated in the host or peer
// range by the role read inside the lock; name and class optional. Returns the key the actor is
// actually enrolled under: the level's clone families share a key (85 trashBitsPile_C on four
// keys, 65 on one GUID), and the host re-keys a true duplicate (a different live actor already
// carries the key) before enrolling, so a broadcast builds its payload from the return, never the
// input. Every caller names its enrolment source: an explicit express seam (the Init broadcast, a
// held-item express, a pile self-seed) mints and announces on any peer, while
// the passive census walk on a client mints nothing for a keyed prop (keyed identity is
// host-authored: a save-loaded prop adopts the host eid by key, a client-born prop mints at its
// express seam) and only tracks it by key; a silent local eid nobody was told about was a
// zombie double-row factory, thousands per join.
enum class EnrollSource : uint8_t { kExpressSeam, kPassiveCensus };
std::wstring MarkPropElement(void* actor, const std::wstring& key, const std::wstring& cls,
                             EnrollSource src);

// The key `actor` may enrol under on the HOST (a client never calls it): `key` itself when no other live actor of
// any lane holds it or the key index cannot answer yet, else a fresh key minted for `actor` (a clone of the
// level's, or a runtime duplicate). `contentSource` is true when the actor was found by the census walk of the
// world as loaded, which only changes how the re-key is logged. Game thread.
std::wstring EnsureUniqueKey(void* actor, const std::wstring& key, const std::wstring& cls, bool contentSource);

// A consumer of the host's prop births: called from MarkPropElement once the HOST has minted `actor`'s eid and the post-alloc
// recheck kept it, on every route that mints (the Init POST body, the census, the seed, the steady re-seed), never on a
// client. THREAD CONTRACT: the callback runs on the game thread inside the mint, with no lock of this module held, so
// it must be lock-light, allocate nothing and call no engine UFunction; a consumer that needs more queues and drains
// at its tick. The table is fixed (kMaxHostPropSubscribers, eight: the walker, bucket, dingus, roomba,
// prop_act_state, prop_act_fire and bury lanes use seven); a subscriber is added once at install and never removed,
// and a second Subscribe of the same function is a no-op. Returns false when the table is full.
using HostPropExpressedFn = void (*)(void* actor, coop::element::ElementId eid);
constexpr size_t kMaxHostPropSubscribers = 8;
bool SubscribeHostPropExpressed(HostPropExpressedFn fn);

// The local element id for `actor`, or kInvalidId.
coop::element::ElementId GetPropElementIdForActor(void* actor);

// True only for a save-loaded native bound as a host-range mirror by the eid-range bind
// (save_identity_bind) and live (a recycled entry self-heals). Read from Element::IsSaveNative
// through the unified reverse, not a separate set, so it cannot be stale relative to the binding.
// MarkPropElement and the seed skip re-minting a local element on a bound native; the pile and
// kerfur reconciles exclude one from the twin doom set. Set right after RegisterPropMirror; dies
// with the element.
bool IsBoundMirrorNative(void* actor);

// Re-points a local Prop element from its actor onto `newActor`, keeping the eid: when this
// peer's own pile re-skins (pile, clump, pile again) the eid follows the new object so the
// held-pose stream and a later grab or destroy resolve it. The Registry reverse follows through
// SetActor. A no-op for an unknown or mirror eid (a mirror rebinds through RegisterPropMirror
// with rebindInPlace). Keyless props only; the tracked keys are untouched. Game thread.
void RebindLocalElementActor(coop::element::ElementId eid, void* newActor);

// The tracked keyed props by key: the props this peer enrolled (MarkPropElement), tracked from a census
// without an element (a client's save-loaded props), or bound as a wire mirror (TrackActorKey). Evicted by
// UnmarkKnownKeyedProp and the reaper. Read only by the enumerations below; a key on the wire resolves
// through coop/props/prop_key_index, which holds every live keyed prop.

// Tracks `actor` under `key`: a wire mirror bound to the sender's key, or a fuzzy match rekeyed to it, so
// the enumerations below count it as the other peers do; idempotent, a no-op for an empty or None key.
void TrackActorKey(void* actor, const std::wstring& key);

// The join sweep's keyed universe: a client's save-loaded keyed props have no element row, the
// index is their tracked membership, so the sweep adjudicates them from these entries (the row
// walk owns the element-bound ones). A snapshot copy under the leaf mutex; validate each by its SlotId
// before use.
struct TrackedKeyEntry {
    void*        actor       = nullptr;
    ue_wrap::reflection::SlotId      slot;
    std::wstring key;
};
void CollectTrackedKeyEntries(std::vector<TrackedKeyEntry>& out);

// Erases the tracked entry for `actor` only if it still maps this key to this actor: a
// recycled-address impostor or an un-reindexed rekey falls out of the sweep universe instead of
// dooming a fresh actor, and the live actor re-enters at the next census.
void EvictTrackedKeyIfStale(void* actor, const std::wstring& key);

// Drops every tracked entry whose actor is dead: an element-less keyed entry has no Registry row,
// so the reaper cannot evict it, and a death without K2_DestroyActor would leak the pair for the
// process. A cold path: the post-purge re-seed edge. Returns the
// count. Game thread.
size_t DrainDeadTrackedKeys();

// The wire keys of every tracked keyed prop, the host's live set. save_transfer snapshots it at
// the blob capture and again at the connect edge and sends an explicit PropDestroy per key the
// blob had that the host has since removed, so the joiner never infers a delete. Keyless
// chipPiles are not in the index (their identity is the eid). A copy under the leaf mutex; no
// reflection.
void CollectTrackedKeyedPropKeys(std::unordered_set<std::wstring>& out);

// The save-time position of every live tracked chipPile by host eid, captured once at the scratch
// save so the host can stamp each pile's snapshot with the position the client loaded it at.
// Keyless piles only; an unseeded pile is minted by the walk (a WARN when it cannot be, or its
// location cannot be read, and that pile carries no key). One pass over the piles on the game thread,
// at the connect edge.
void CollectTrackedPileTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out);

// The same capture for every live garbage clump: a clump at rest is in the scratch save as a clump
// (it is an int_primitive, written whatever holds it), so the joiner loads its own copy at this
// position. Kept apart from the piles': what reads the pile map means a PILE at that key.
void CollectTrackedClumpTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out);

// The save-time position of every live off-form kerfur by host eid, at the same instant and with
// the same inline self-seed of an unseeded eid; the host carries it on a window turn-on's
// KerfurConvert so the joining client retires its stale local off-prop at the exact key. One
// pass over the off-form kerfurs, game thread, connect edge.
void CollectTrackedKerfurTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out);

// The save-time position of every live keyed prop by host eid: a keyed prop rides the snapshot at
// the host's current position, and the joiner's own loadObjects has returned before it lands, so
// the diverged-position flush re-asserts a host-moved position at quiescence, which heals a host
// move inside the join window. The index copied under the leaf mutex, positions read outside it.
// Game thread, connect edge.
void CollectTrackedKeyedPropTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out);

// The one-shot seed: a GUObjectArray walk that populates KnownKeyedProps and creates the Prop
// element shadows for every live keyed interactable; latched, safe to call again. Two phases,
// the walk without the lock and a bulk insert under it.
void SeedKnownKeyedProps();

// The seed walk without the latch. The boot seed runs before VOTV's boot-time level travel, so
// its actors are all dead afterwards and the new level's placed props fire no catchable Init,
// leaving the host tracking a few dozen runtime props instead of about 2,000. This re-walks and
// adds every live keyed interactable not yet tracked; idempotent, paired with the reaper. Returns
// the count added. Expensive: on a world-change edge, never per tick. With `outNewActors` it
// yields the adopted actors, and the steady re-seed broadcasts one incremental PropSpawn each
// (MTA's entity-add streaming) instead of a bracketed snapshot, which would re-arm the client's
// divergence sweep.
size_t ReSeedKnownKeyedProps(std::vector<void*>* outNewActors = nullptr);


// The steady re-seed as a scan-hub consumer: the shared sliced pass collects keyed-interactable
// candidates ({obj, SlotId}), and a budgeted drain (about 1 ms per tick)
// adjudicates them with the seed's own semantics (the known-set mark under the leaf mutex is the sole
// newness authority; the mint and the late delivery run outside it). Game thread; Install latches,
// Drain returns early on an empty queue.
void InstallReseedScanConsumer();
void DrainReseedQueue();

// The reaper's gameplay-versus-menu verdict, published for the re-seed gate; written by
// registry_reaper only.
void SetReaperInGameplayWorld(bool inGameplay);

// The world-coherence stamp: every seed walk stamps the live gameplay UWorld it expressed, and the
// snapshot trigger refuses to open a bracket (a destructive contract) unless the stamped world is
// still the live one. O(1), by index, so a world swap's purge kills the stamp with no latency.
bool HasSeededOnce();                   // the boot-seed latch
bool IsRegistrySeededForCurrentWorld();  // the stamp is non-null and alive by index
uint64_t SeedGeneration();              // bumps at the tail of every seed walk

// The purge-episode flag: true between the reaper's mass-purge detection and the episode-end
// re-seed, while the registry drains the purged elements and must not be expressed. Needed
// beside the stamp, since a save load can leave the stamped UWorld alive while the registry is
// majority-dead. net_pump owns the edges; the snapshot gate reads it.
void SetInPurgeEpisode(bool active);
bool InPurgeEpisode();

// The retire of one dead local Prop element, the scan's, the end handler's (coop/props/prop_end) and the
// world's end's (coop/element/world_end): the element is taken only while the one under `eid` still names
// `actor` at `slot`, so a destroy seam or a rebind that had it first leaves nothing here. It is drained from the
// manager through the deleter, with the actor-keyed bookkeeping, and nothing is sent. `tellable` says its end is a
// PropDestroy's to tell: a kerfur's is KerfurConvert's. Game thread.
struct Retired {
    bool taken    = false;
    bool tellable = false;
};
Retired RetireDeadLocal(coop::element::ElementId eid, void* actor, ue_wrap::reflection::SlotId slot);

// The dead-element reaper: every local Prop element whose actor the engine purged (dead by index)
// is retired (RetireDeadLocal), minus the wire PropDestroy (a mass purge is engine teardown, not a
// gameplay destroy). A save load flags about 2,000 props PendingKill at once without firing K2_DestroyActor,
// and leaked shadows exhaust the 16384 caps, after which new props are silently untracked; a change of
// world retires its rows at once (coop/element/world_end). Reaps by eid with a mirror gate (a recycled address could
// otherwise kill a live new element); capped per call so a backlog drains over a few scans.
// Game thread. With `outReapedEids` it yields each tellable evicted eid, and the steady-state
// reaper broadcasts a PropDestroy per eid on the host, so a prop that ended with no end of play
// (an actor that never began play, one streamed out and later collected) propagates by identity.
size_t ReapDeadLocalPropElements(size_t maxEvictions,
                                 std::vector<coop::element::ElementId>* outReapedEids = nullptr);

// The self-test (VOTVCOOP_RUN_PROPREAP_TEST): a synthetic dead local element (a sentinel actor,
// index -1) must be reaped, its maps cleared and its eid freed after a flush, and a live one left
// alone. Logs PASS or FAIL. Game thread.
bool DebugCheckPropElementReap();

}  // namespace coop::prop_element_tracker
