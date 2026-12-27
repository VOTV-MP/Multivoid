// coop/props/prop_element_tracker.cpp -- the enrolment owner for keyed props: the processed-Init
// dedupe set, the known-keyed set, MarkPropElement (the one place a local Prop Element is minted,
// with the host's key-uniqueness authority), the actor-to-eid reads, the save-time transform
// captures, the dead-Element reaper and its self-test. The census walk lives in prop_census.cpp and
// the tracked keys in prop_tracked_keys.cpp.

#include "coop/props/prop_element_tracker.h"

#include "prop_element_tracker_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/eid_lifetime_trace.h"  // RecordCaptureEid, the host's capture trace
#include "coop/element/element_deleter.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/prop.h"
#include "coop/element/registry.h"
#include "coop/creatures/kerfur_entity.h"  // IsKerfurActor, the client-mint gate
#include "coop/net/session.h"
#include "coop/player/hand_item.h"  // hand-axis boundary: CollectHandAxisActors (SeedWalk_ skip; local hand + remote mirrors)
#include "coop/props/named_child.h"     // which child actors are props of the session
#include "coop/props/prop_synth_key.h"  // MintFreshKeyForDuplicate, the host's re-key of a clone
#include "coop/props/prop_key_index.h"  // AnotherHolder, the host's uniqueness check
#include "coop/interactables/drive_payload_sync.h"
#include "ue_wrap/engine/engine.h"  // TryGetActorLocation
#include "ue_wrap/core/game_thread.h"  // IsGameThread; setKey is a dispatch, so the re-key is game-thread gated
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::prop_element_tracker {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

// ---- the session pointer ----
std::atomic<coop::net::Session*> g_session_ptr{nullptr};

inline coop::net::Session* LoadSession() {
    return g_session_ptr.load(std::memory_order_acquire);
}

// ---- the host-birth subscribers (the header's thread contract) ----
std::atomic<HostPropExpressedFn> g_hostSubscribers[kMaxHostPropSubscribers];

// ---- the processed-Init dedupe set ----
// It holds the actors this peer has expressed a birth for, or must not express one for, added at
// those seams and removed by the destroy seam; the cap is a backstop, and on overflow inserts stop but
// the set is not cleared (clearing would let every tracked actor's next express re-broadcast it).
// Each entry holds the actor's SlotId, so a mark left by a dead actor never reads as a new one's.
// Mutexed; no engine call under the lock.
std::mutex g_processedInitMutex;
std::unordered_map<void*, R::SlotId> g_processedInitActors;
constexpr size_t kProcessedInitCap = 16384;
std::atomic<bool> g_processedInitOverflowLogged{false};

// ---- the known-keyed set ----
// The live keyed interactables: filled by the census walks (the seed at Install, the re-seeds) and by
// every express of a birth (insert), emptied by the destroy seam (evict), each with its SlotId. Engine state, not session
// state: not cleared at disconnect, since actors outlive sessions (MTA's per-type managers keep the
// same live list). The census marks it through NoteKnownKeyed (prop_element_tracker_detail.h).
std::atomic<bool> g_knownKeyedPropsOverflowLogged{false};

// ---- the Prop Element ----
// Every Prop Element, this peer's locals and remote_prop's wire mirrors, is owned by the one
// MirrorManager<Prop> (PropMirrors()). Unlike the NPC manager, a Prop manager mixes locals and
// mirrors on one peer; the per-element IsMirror() flag routes each destructor and selects the
// disconnect drain. The actor-to-eid reverse is the unified Registry's (EidForActor), which
// covers locals and mirrors, so GetPropElementIdForActor re-imposes the locals-only contract with
// an IsMirror filter; a two-concurrent-mint race is resolved by MarkPropElement's post-alloc
// double-check. No PRE-to-POST handoff: the Element is created at Init POST, when the actor
// already exists.
using coop::element::PropMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// Whether an actor is a save-loaded native is an Element field (IsSaveNative, set by
// save_identity_bind); an actor-keyed set could read stale relative to the binding.

// The key-to-actor map lives in prop_tracked_keys.cpp; this file reaches it through
// TrackKeyForActor_ and EraseTrackedKeyForActor_.

}  // namespace

// Shared with the census walk (prop_element_tracker_detail.h).
std::mutex g_knownKeyedPropsMutex;
bool g_marksAlone = false;

namespace {

// Each known actor with the SlotId it was marked under: the address alone is the next prop's too.
std::unordered_map<void*, R::SlotId> g_knownKeyedProps;

// The known mark of the object `slot` names, and no other's at its address.
void EraseKnownKeyedOf_(void* actor, R::SlotId slot) {
    std::lock_guard<std::mutex> lk(g_knownKeyedPropsMutex);
    const auto it = g_knownKeyedProps.find(actor);
    if (it != g_knownKeyedProps.end() && it->second == slot) g_knownKeyedProps.erase(it);
}

// The local Element of `actor`, taken out of the manager and routed through the ElementDeleter: a destroy can come under
// code still holding a raw pointer to it, which an instant ~Prop would free. The deferred eid stays allocated until the
// flush, so an AllocAndInstall before it cannot re-pop it. The reverse entry clears in ~Element at the flush, and
// IsBeingDeleted gates a second drain of the same actor. A mirror is not ours to drain. With `only`, the element must
// name that object.
void TakeLocalElement_(void* actor, const R::SlotId* only) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid == coop::element::kInvalidId) return;
    coop::element::Element* el = coop::element::Registry::Get().Get(eid);
    if (!el || el->IsMirror() || el->IsBeingDeleted()) return;
    if (only && !el->Names(actor, *only)) return;
    if (auto taken = PropMirrors().Take(eid))
        coop::element::ElementDeleter::Get().Enqueue(std::move(taken));
}

}  // namespace

bool NoteKnownKeyed(void* actor, R::SlotId slot) {
    const auto it = g_knownKeyedProps.find(actor);
    if (it != g_knownKeyedProps.end()) {
        if (g_marksAlone || it->second == slot) return false;
        it->second = slot;
        return true;
    }
    if (g_knownKeyedProps.size() >= kKnownKeyedPropsCap) return false;
    g_knownKeyedProps.emplace(actor, slot);
    return true;
}

// ---- setters and role reads ----

void SetSession(coop::net::Session* session) {
    g_session_ptr.store(session, std::memory_order_release);
}

bool SessionIsHost() {
    auto* s = LoadSession();
    return s != nullptr && s->role() == coop::net::Role::Host;
}

bool SessionIsClient() {
    auto* s = LoadSession();
    return s != nullptr && s->role() == coop::net::Role::Client;
}

// ---- processed-Init accessors ----

void MarkProcessedInit(void* actor) {
    if (!actor) return;
    MarkProcessedInit(actor, R::SlotOf(actor));
}

void MarkProcessedInit(void* actor, R::SlotId slot) {
    if (!actor) return;
    std::lock_guard<std::mutex> lk(g_processedInitMutex);
    const auto it = g_processedInitActors.find(actor);
    if (it != g_processedInitActors.end()) {
        it->second = slot;  // a dead actor's mark at this address is taken over
        return;
    }
    if (g_processedInitActors.size() >= kProcessedInitCap) {
        if (!g_processedInitOverflowLogged.exchange(true)) {
            UE_LOGW("prop_element_tracker: g_processedInitActors hit %zu cap; stopping inserts (Destroy-pruned in steady state -- if this fires we have an Init/Destroy imbalance)",
                    kProcessedInitCap);
        }
        return;
    }
    g_processedInitActors.emplace(actor, slot);
}

bool HasProcessedInit(void* actor) {
    if (!actor) return false;
    R::SlotId slot;
    {
        std::lock_guard<std::mutex> lk(g_processedInitMutex);
        const auto it = g_processedInitActors.find(actor);
        if (it == g_processedInitActors.end()) return false;
        slot = it->second;
    }
    return g_marksAlone || R::IsSlotStill(actor, slot);  // a mark of the object that was here before reads unmarked
}

void UnmarkProcessedInit(void* actor) {
    if (!actor) return;
    std::lock_guard<std::mutex> lk(g_processedInitMutex);
    g_processedInitActors.erase(actor);
}

void UnmarkProcessedInit(void* actor, R::SlotId slot) {
    if (!actor) return;
    std::lock_guard<std::mutex> lk(g_processedInitMutex);
    const auto it = g_processedInitActors.find(actor);
    if (it != g_processedInitActors.end() && it->second == slot) g_processedInitActors.erase(it);
}

size_t ClearProcessedInit() {
    std::lock_guard<std::mutex> lk(g_processedInitMutex);
    const size_t n = g_processedInitActors.size();
    g_processedInitActors.clear();
    g_processedInitOverflowLogged.store(false);
    return n;
}

// ---- known-keyed maintenance ----

void MarkKnownKeyedProp(void* actor) {
    if (!actor) return;
    MarkKnownKeyedProp(actor, R::SlotOf(actor));
}

void MarkKnownKeyedProp(void* actor, R::SlotId slot) {
    if (!actor) return;
    std::lock_guard<std::mutex> lk(g_knownKeyedPropsMutex);
    // Not noted and not there: the cap refused a new address.
    if (!NoteKnownKeyed(actor, slot) && !g_knownKeyedProps.count(actor) && !g_knownKeyedPropsOverflowLogged.exchange(true)) {
        UE_LOGW("prop_element_tracker: g_knownKeyedProps hit %zu cap; stopping inserts (snapshot will under-report -- "
                "Init/Destroy imbalance bug?)",
                kKnownKeyedPropsCap);
    }
}

void UnmarkKnownKeyedProp(void* actor) {
    if (!actor) return;
    {
        std::lock_guard<std::mutex> lk(g_knownKeyedPropsMutex);
        g_knownKeyedProps.erase(actor);
    }
    // Drop the tracked key first, under its own leaf mutex, only if it still points at this actor
    // (an address recycle that re-tracked a newer prop is left intact).
    EraseTrackedKeyForActor_(actor);
    TakeLocalElement_(actor, nullptr);
}

void UnmarkKnownKeyedProp(void* actor, R::SlotId slot) {
    if (!actor) return;
    EraseKnownKeyedOf_(actor, slot);
    EraseTrackedKeyForActor_(actor, slot);
    TakeLocalElement_(actor, &slot);
}

// True iff `actor` is a save-loaded native bound as a host-range mirror (the IsSaveNative flag)
// and still the live occupant of its slot; sourced from the Registry reverse and the Element
// field, so it never reads stale relative to the binding, and a recycled address reads false.
bool IsBoundMirrorNative(void* actor) {
    if (!actor) return false;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid == coop::element::kInvalidId) return false;
    coop::element::Element* el = coop::element::Registry::Get().Get(eid);
    if (!el || !el->IsSaveNative()) return false;
    return el->HoldsLive(actor);  // recycled/dead -> false
}

// ---- EnsureUniqueKey ----
// The host is the key-uniqueness authority (MTA: the server owns element-id uniqueness). VOTV's
// level content carries duplicate interactable Keys, present before any save record loads (85
// trashBitsPile_C in untitled_1 share four baked keys), the game keeps any non-None key
// unchecked, and a New Game saves them all; every identity layer assumes uniqueness: a clone
// family funnels its wire rows onto one actor and the join reconcile re-expresses the rest into
// occupied positions. A keyed actor enrolling while a different live actor carries its Key is
// re-keyed before anything sees it. The new key persists for an actor that lives to a save; an
// actor that a save's load then destroys (loadObjects re-creates every actor_save from its
// records) takes its throwaway key with it, at no cost beyond the mint. A dead incumbent is a
// loadObjects re-create inheriting its identity, spared by the liveness check. The key index
// answers whether another live actor holds the key; when it cannot answer (before its session
// seed; with no current world; while a birth is still loading), the actor enrols under its key and such enrolments are counted, the
// first and each power of two said.
std::wstring EnsureUniqueKey(void* actor, const std::wstring& key, const std::wstring& cls, bool contentSource) {
    std::wstring enrollKey = key;
    // A computer part that went through the garbage bin comes back as a loose prop under the part's key, which no peer
    // spawns and no guest may take. It is a new prop, so it takes a new key. [dev] binkey: the drill's red arm keeps it.
    if (coop::named_child::IsNamedKey(enrollKey) && !ue_wrap::engine::IsChildActor(actor) &&
        !coop::named_child::Red("binkey")) {
        const std::wstring fresh = coop::prop_synth_key::MintFreshKeyForDuplicate(actor);
        if (!fresh.empty()) {
            UE_LOGI("prop_element_tracker: '%ls' left the base computer with the part's key '%ls' -- re-keyed '%ls'",
                    cls.c_str(), enrollKey.c_str(), fresh.c_str());
            return fresh;
        }
        UE_LOGW("prop_element_tracker: '%ls' keeps the computer part's key '%ls': its setKey did not take", cls.c_str(),
                enrollKey.c_str());
    }
    if (!enrollKey.empty() && enrollKey != L"None") {
        const auto held = coop::prop_key_index::AnotherHolder(enrollKey, actor);
        if (held == coop::prop_key_index::Read::Pending) {
            // Counted, and said at the first and at each power of two, so a later skip is never silent.
            static std::atomic<uint64_t> sUnchecked{0};
            const uint64_t n = sUnchecked.fetch_add(1, std::memory_order_relaxed) + 1;
            if ((n & (n - 1)) == 0)
                UE_LOGW("prop_element_tracker: KEY-UNIQUENESS unchecked -- the key index could not answer for '%ls' "
                        "on '%ls'; enrolling under its key (%llu unchecked this run)", enrollKey.c_str(), cls.c_str(),
                        static_cast<unsigned long long>(n));
        } else if (held == coop::prop_key_index::Read::Hit) {
            ue_wrap::FVector dupLoc{};
            const char* const dupUnread =
                ue_wrap::engine::TryGetActorLocation(actor, dupLoc) ? "" : " (unread)";
            const std::wstring fresh = coop::prop_synth_key::MintFreshKeyForDuplicate(actor);
            if (!fresh.empty() && fresh != enrollKey) {
                // By `contentSource`: the passive census walks the world, at the session seed (the world as
                // loaded, where the level's clone families sit, re-keyed on every load) and at its
                // re-seeds, so a duplicate it finds is reported plainly: INFO. Any other source is a
                // live birth carrying a key a live actor already holds, a runtime clone worth a look:
                // WARN. The FAILED branch below stays a warning.
                UE_LOG_AT(contentSource ? ue_wrap::log::Level::Info : ue_wrap::log::Level::Warn,
                        "prop_element_tracker: KEY-UNIQUENESS -- second live actor carried Key '%ls': "
                        "'%ls' loc=(%.1f,%.1f,%.1f)%s re-keyed -> '%ls' (%s; host key "
                        "authority -- the new key persists if the actor lives to a save)",
                        enrollKey.c_str(), cls.c_str(), dupLoc.X, dupLoc.Y, dupLoc.Z, dupUnread,
                        fresh.c_str(), contentSource ? "found by the census" : "a live birth carrying it");
                enrollKey = fresh;
            } else {
                UE_LOGW("prop_element_tracker: KEY-UNIQUENESS -- re-key FAILED for duplicate '%ls' "
                        "key='%ls' loc=(%.1f,%.1f,%.1f)%s -- enrolling under the duplicate (pre-fix behavior)",
                        cls.c_str(), enrollKey.c_str(), dupLoc.X, dupLoc.Y, dupLoc.Z, dupUnread);
            }
        }
    }
    return enrollKey;
}

// ---- MarkPropElement ----
// Role-aware allocation: the host mints in the host range, a client in the peer range; without
// the split both peers popped the host range for unrelated actors, and a client's Registry::Get
// (host eid) resolved to its own local Prop. No session (the boot seed) defaults to the peer
// range, the safe side. Idempotency is a Registry reverse probe, and the commit is the
// AllocAndInstall, which writes the reverse at id assignment; the post-alloc double-check (the
// reverse not equal to our eid) resolves a concurrent mint by dropping ours.
std::wstring MarkPropElement(void* actor, const std::wstring& key, const std::wstring& cls,
                             EnrollSource src) {
    if (!actor) return key;
    // Never mint a local Element on an actor already bound as a save-native mirror: the post-load
    // census walk would otherwise re-localise every bound native. A no-op in normal play.
    if (IsBoundMirrorNative(actor)) return key;
    // A child actor is refused, the game's own rule (Aprop_C::ignoreSave = ignoreSav ||
    // IsChildActor()): its parent's construction script spawns, positions and destroys it on every
    // peer, and its Key is minted per peer, so enrolling one gave it a wire identity (the host
    // broadcast its kerfur eye cameras as world props; the joiner materialised floating cameras and
    // its own were doomed by the sweep). One gate at the one enrolment owner keeps child actors out
    // of the table, the index, the snapshot, the reaper and the sweep on both peers, but for the base
    // computer's loose parts, which carry a key of ours (coop/props/named_child).
    if (coop::named_child::Excluded(actor)) {
        UE_LOGI("prop_element_tracker: child-actor enroll REFUSED cls='%ls' key='%ls' actor=%p "
                "(parent-owned sub-actor; never an independent wire identity)",
                cls.c_str(), key.c_str(), actor);
        return key;
    }
    // A client never mints an eid for a kerfur prop: its identity is host-managed (the host owns
    // the KerfurId and the host-range eid; the client adopts the host's mirror through
    // KerfurConvert or the snapshot), and a client mint was the grab-dupe root. The host registers
    // its kerfur props normally. Read outside the lock (reflection only), gated on the same role
    // read the allocation range uses.
    const bool isKerfur = coop::kerfur_entity::IsKerfurActor(actor);
    // Any existing binding for this actor, local or mirror, means it is tracked, so never mint a
    // second local on top; this also blocks a local over a live mirror actor. The early-out makes
    // the key-uniqueness detector below first-enrolment only: a flow that enrols keyed props before
    // the role reads Host has to be checked against it (today's only path sets the session before the
    // boot census).
    if (coop::element::Registry::Get().EidForActor(actor) != coop::element::kInvalidId) return key;
    auto* s = LoadSession();
    const bool isHost = (s != nullptr && s->role() == coop::net::Role::Host);
    if (isKerfur && s != nullptr && s->role() == coop::net::Role::Client) return key;  // a client never mints a kerfur
    // No passive mint on a client: a client's census walk must not mint an Element for a keyed
    // prop, since keyed identity is host-authored (a save-loaded prop adopts the host eid by key; a
    // client-born prop mints at its express seam, which broadcasts the identity in the same
    // breath). A silent census mint produced ~2,200 zombie double rows per join. The actor is
    // tracked by key instead (the sweep's universe reads it; the adopt burst resolves through the key
    // index, which holds it anyway). No session keeps minting.
    //
    // The keyless trash lineage (a chip pile, a garbage clump) is the same case: the host owns the
    // pile's id, and the client's native binds it directly (pile_spawn_bind). A client-minted id was
    // never sent and was retired at the bind, a mint-and-retire per pile at every join that could
    // exhaust the client's band on a save with enough piles. The join sweep walks the unbound natives
    // itself and no reader needs an id before the host's arrives.
    if (src == EnrollSource::kPassiveCensus && s != nullptr && s->role() == coop::net::Role::Client &&
        ue_wrap::prop::IsTrashActor(actor))
        return key;
    if (src == EnrollSource::kPassiveCensus && s != nullptr &&
        s->role() == coop::net::Role::Client && !key.empty() && key != L"None") {
        TrackKeyForActor_(actor, key, R::SlotOf(actor));
        return key;
    }
    // A client never re-keys: the host is the key-uniqueness authority (EnsureUniqueKey).
    const std::wstring enrollKey =
        isHost ? EnsureUniqueKey(actor, key, cls, src == EnrollSource::kPassiveCensus) : key;
    auto el = std::make_unique<coop::element::Prop>();
    auto toStr = [](const std::wstring& w) {
        std::string s; s.reserve(w.size());
        for (wchar_t c : w) s.push_back(static_cast<char>(c & 0xFF));
        return s;
    };
    if (!enrollKey.empty()) el->SetName(toStr(enrollKey));
    if (!cls.empty()) el->SetTypeName(toStr(cls));
    // Capture the SlotId while the actor is live, so the late-joiner snapshot can validate the
    // pointer with IsLiveAt without dereferencing it after a purge; reused for the tracked keys.
    const R::SlotId internalIdx = R::SlotOf(actor);
    el->SetActor(actor, internalIdx);
    // AllocAndInstall into the one manager (the host range when host, the peer range when client;
    // not a mirror). On failure the Element is dropped inside.
    const coop::element::ElementId eid =
        PropMirrors().AllocAndInstall(std::move(el), isHost);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("prop_element_tracker: PropMirrors().AllocAndInstall returned kInvalidId "
                "for actor=%p key='%ls' -- Prop Element not registered "
                "(Registry exhausted / lifetime bug?)",
                actor, enrollKey.c_str());
        return enrollKey;
    }
    // Re-check after the alloc window: AllocAndInstall wrote the reverse at id assignment, and if a
    // concurrent mint of this actor won it, ours is taken back out and routed through the
    // ElementDeleter, as every drained Element is. Exactly one of two racers' writes wins, so exactly
    // one survives.
    if (coop::element::Registry::Get().EidForActor(actor) != eid) {
        if (auto taken = PropMirrors().Take(eid))
            coop::element::ElementDeleter::Get().Enqueue(std::move(taken));
        return enrollKey;
    }
    // Track the actor by key, after the commit and only on the winning path, so the tracked keys and
    // the reverse stay consistent.
    TrackKeyForActor_(actor, enrollKey, internalIdx);
    // A data drive's row travels with its enrolment (drive_payload_sync): the host's, and a client's own.
    coop::drive_payload_sync::OnEnrolled(actor, static_cast<uint32_t>(eid));
    if (isHost) {
        for (auto& slot : g_hostSubscribers) {
            if (HostPropExpressedFn fn = slot.load(std::memory_order_acquire)) fn(actor, eid);
        }
    }
    return enrollKey;
}

bool SubscribeHostPropExpressed(HostPropExpressedFn fn) {
    if (!fn) return false;
    for (auto& slot : g_hostSubscribers) {
        HostPropExpressedFn held = nullptr;
        if (slot.compare_exchange_strong(held, fn, std::memory_order_acq_rel)) return true;
        if (held == fn) return true;
    }
    return false;
}

coop::element::ElementId GetPropElementIdForActor(void* actor) {
    if (!actor) return coop::element::kInvalidId;
    // The Registry reverse covers locals and mirrors; this accessor's contract is locals only (the
    // destroy PRE gate and the Init POST stamp act on owned locals), so a mirror actor resolves to
    // kInvalidId.
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid == coop::element::kInvalidId) return coop::element::kInvalidId;
    coop::element::Element* el = coop::element::Registry::Get().Get(eid);
    if (!el || el->IsMirror()) return coop::element::kInvalidId;
    return eid;
}

void RebindLocalElementActor(coop::element::ElementId eid, void* newActor) {
    // Game thread only (every morph edge runs there).
    if (eid == coop::element::kInvalidId || eid == 0u || !newActor) return;
    coop::element::Element* el = coop::element::Registry::Get().Get(eid);
    if (!el) return;
    if (el->IsMirror()) {
        // A mirror eid is the wrong path: remote_prop::RegisterPropMirror owns mirror rebinds.
        // Defensive; trash_channel only calls this for a local eid.
        UE_LOGW("prop_element_tracker::RebindLocalElementActor: eid=%u is a MIRROR -- ignoring "
                "(use RegisterPropMirror rebindInPlace)", eid);
        return;
    }
    void* oldActor = el->GetActor();
    if (el->HoldsLive(newActor)) return;  // idempotent; another object at the old address is not
    // Re-point the Element and its cached liveness index so ResolveLiveActorByEid resolves the new
    // rendering; SetActor maintains the Registry reverse.
    el->SetActor(newActor, R::SlotOf(newActor));
    UE_LOGI("prop_element_tracker::RebindLocalElementActor: eid=%u re-pointed %p -> %p (morph re-skin)",
            eid, oldActor, newActor);
}

// The capture's two ways to walk a trash actor and not key it, counted per capture walk on the game
// thread (each walk resets them, so every join's first failure is said); each says its first and then
// every 100th.
static uint32_t g_captureMintDeclined = 0;
static uint32_t g_captureLocUnread    = 0;
static bool CaptureDeclineSaid_(uint32_t& n) { return ++n == 1 || n % 100 == 0; }

// MTA divergence: its server mints an element's id at creation (CElement.cpp:39) and the entity add
// only carries it (CEntityAddPacket.cpp:103), and content the client already holds is addressed by
// model, position and radius (CBuildingRemovalSA.cpp:28-75). The joiner's natives are that kind of
// content, so ours is keyed by the pose its save holds, and this walk is the only place the key is
// written.
//
// The save-time position of every live tracked trash actor of one form, by host eid: read right
// after the scratch save was serialised (save_transfer's capture, the same game-thread tick), so
// the value equals what the joining client loads its native at. Keyless only (a keyed Aprop_C is
// covered by the key diff). A live one with no eid is not yet re-minted, not absent: the
// world-change re-seed can still be deferred at the connect instant, and VOTV's one persistent
// UWorld keeps the world stamp live, so the seeded-for-world test is no signal; the eid is minted
// here (register only, idempotent), identical to the one the deferred re-seed later broadcasts.
// The eids are minted in slot order. Game thread.
static void CollectTrackedTrashTransforms_(
    bool clumps, std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out) {
    g_captureMintDeclined = g_captureLocUnread = 0;
    // The lineage test, asked once a class.
    const std::vector<void*> trash = ue_wrap::object_index::InstancesWhere(
        clumps ? +[](void*, void* inst) { return ue_wrap::prop::IsGarbageClump(inst); }
               : +[](void*, void* inst) { return ue_wrap::prop::IsChipPile(inst); });
    int minted = 0;
    for (void* obj : trash) {
        if (!R::IsLive(obj)) continue;
        coop::element::ElementId eid = GetPropElementIdForActor(obj);
        if (eid == coop::element::kInvalidId || eid == 0u) {
            MarkPropElement(obj, L"", R::ClassNameOf(obj),
                            EnrollSource::kPassiveCensus);             // mint now (register-only, idempotent; keyless -> census branch inert)
            eid = GetPropElementIdForActor(obj);                      // resolves in-call (minted before return)
            if (eid == coop::element::kInvalidId || eid == 0u) {
                // The capture is the only writer of the join's key, so a pile it walks and does not
                // key is one the joiner's native cannot bind: say so, never skip it quietly.
                if (CaptureDeclineSaid_(g_captureMintDeclined))
                    UE_LOGW("prop_element_tracker: the capture could not mint an eid for %p (%ls) -- "
                            "mint declined, so it carries no save-time key (#%u)",
                            obj, R::ClassNameOf(obj).c_str(), g_captureMintDeclined);
                continue;
            }
            ++minted;
        }
        ue_wrap::FVector at{};
        if (!ue_wrap::engine::TryGetActorLocation(obj, at)) {
            if (CaptureDeclineSaid_(g_captureLocUnread))
                UE_LOGW("prop_element_tracker: the capture could not read the location of eid=%u %p (%ls) -- "
                        "location unread, so it carries no save-time key (#%u)",
                        static_cast<unsigned>(eid), obj, R::ClassNameOf(obj).c_str(), g_captureLocUnread);
            continue;
        }
        out[eid] = at;
        coop::dev::eid_lifetime_trace::RecordCaptureEid(obj, static_cast<uint32_t>(eid));  // the capture trace
    }
    if (minted > 0)
        UE_LOGI("prop_element_tracker: the capture self-seeded %d unseeded live %s (world-change re-seed "
                "still deferred at capture) -> %zu save-time xform(s)",
                minted, clumps ? "garbage clump(s)" : "chipPile(s)", out.size());
}

void CollectTrackedPileTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out) {
    CollectTrackedTrashTransforms_(/*clumps=*/false, out);
}

void CollectTrackedClumpTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out) {
    CollectTrackedTrashTransforms_(/*clumps=*/true, out);
}

void CollectTrackedKerfurTransforms(
    std::unordered_map<coop::element::ElementId, ue_wrap::FVector>& out) {
    // The host's save-time off-form kerfur positions, keyed by host eid: the same capture and
    // self-seed as the piles, gated to the kerfur prop lineage. A kerfur off-prop is a keyed Aprop,
    // so the self-seed mints with its real key. The host stamps this position onto the
    // KerfurConvert when it turns the kerfur on in the join window, and the joining client retires
    // its stale local off-prop at that key. Game thread.
    int minted = 0;
    for (void* obj : ue_wrap::object_index::InstancesWhere(  // off-form kerfurs only
             [](void* cls, void*) { return coop::kerfur_entity::IsKerfurPropClass(cls); })) {
        if (!R::IsLive(obj)) continue;
        coop::element::ElementId eid = GetPropElementIdForActor(obj);
        if (eid == coop::element::kInvalidId || eid == 0u) {
            const std::wstring key = ue_wrap::prop::GetInteractableKeyString(obj);  // kerfur off-prop is keyed
            // Labelled passive: a census-time walk, not the grab-edge self-seed. Host only in
            // practice; on a client the kerfur gate exits before the mint.
            MarkPropElement(obj, (key == L"None") ? std::wstring() : key, R::ClassNameOf(obj),
                            EnrollSource::kPassiveCensus);
            eid = GetPropElementIdForActor(obj);  // resolves in-call (minted before return)
            if (eid == coop::element::kInvalidId || eid == 0u)
                continue;  // mint declined (registry full) -> no save-time key for this kerfur (live-pose fallback)
            ++minted;
        }
        ue_wrap::FVector at{};
        if (!ue_wrap::engine::TryGetActorLocation(obj, at)) continue;   // no read, no save-time position
        out[eid] = at;
        coop::dev::eid_lifetime_trace::RecordCaptureEid(obj, static_cast<uint32_t>(eid));  // the capture trace
    }
    if (minted > 0)
        UE_LOGI("prop_element_tracker: CollectTrackedKerfurTransforms self-seeded %d unseeded live "
                "kerfur off-prop(s) -> %zu kerfur save-time xform(s)", minted, out.size());
}

// ---- the dead-Element retire and reaper ----
// Both go by eid, not by actor pointer, so a recycled actor address cannot fool them.

Retired RetireDeadLocal(coop::element::ElementId eid, void* actor, R::SlotId slot) {
    // Only the element that still names this actor: the destroy seam may have taken it first, and a rebind
    // moves it onto a successor.
    coop::element::Prop* const el = PropMirrors().Get(eid);
    if (!el || !el->Names(actor, slot)) return {};
    // The marks and the tracked key of the retired object die with it, each only while it still holds that object's
    // SlotId: a new prop born at the address keeps its own. The reverse entry clears in ~Element at the flush.
    EraseKnownKeyedOf_(actor, slot);
    UnmarkProcessedInit(actor, slot);
    EraseTrackedKeyForActor_(actor, slot);
    // Take the dead Element out of the manager by eid and defer its destruction to the game-thread flush,
    // UnmarkKnownKeyedProp's drain.
    auto taken = PropMirrors().Take(eid);
    Retired out;
    out.taken = static_cast<bool>(taken);
    // A kerfur prop's lifecycle is KerfurConvert's: a PropDestroy racing the convert poll's ~200 ms drain
    // would make the client drop and re-convert the kerfur, a dupe. The type name is the signal, since the
    // dead actor cannot be read.
    out.tellable = out.taken && taken->GetTypeName().find("kerfurOmega") == std::string::npos;
    coop::element::ElementDeleter::Get().Enqueue(std::move(taken));
    return out;
}

size_t ReapDeadLocalPropElements(size_t maxEvictions,
                                 std::vector<coop::element::ElementId>* outReapedEids) {
    if (maxEvictions == 0) return 0;
    // One mutex-guarded copy of (actor, eid, SlotId, mirror) per Prop Element; no Element*
    // deref after the Registry mutex releases, and the cached index validates each actor without
    // dereferencing a possibly purged pointer.
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    coop::element::Registry::Get().SnapshotActorsByType(
        coop::element::ElementType::Prop, pairs);
    size_t evicted = 0;
    for (const auto& pr : pairs) {
        if (evicted >= maxEvictions) break;
        if (pr.mirror) continue;                                   // wire mirror -> host's PropDestroy owns it
        if (pr.Live()) continue;  // actor alive -> keep
        const Retired retired = RetireDeadLocal(pr.id, pr.actor, pr.slot);
        if (!retired.taken) continue;  // already taken, its end told by whoever took it
        if (outReapedEids && retired.tellable) outReapedEids->push_back(pr.id);
        ++evicted;
    }
    if (evicted > 0) {
        UE_LOGI("prop_element_tracker: reaped %zu dead local Prop Element(s), unannounced "
                "(mass-purge / level-transition cleanup; scanned %zu Prop Element(s), cap %zu/call)",
                evicted, pairs.size(), maxEvictions);
    }
    return evicted;
}

// ---- the reaper self-test ----

bool DebugCheckPropElementReap() {
    // A sentinel actor address never dereferenced: IsLiveAt rejects it on the negative-index
    // fast path, its marks are made with no slot, and ~Prop does not own the actor.
    // The registry's actor reverse holds a slot and serial, so it never resolves this address: a
    // purged actor's address is unbound by definition, and registration is asked of the element.
    void* deadActor = reinterpret_cast<void*>(static_cast<uintptr_t>(0xDEAD0001));
    auto* s = LoadSession();
    const bool isHost = (s != nullptr && s->role() == coop::net::Role::Host);

    // A synthetic dead local Element wired as a real one (the manager and the actor-keyed sets),
    // with no slot so the reaper classifies it dead: an actor the engine mass-purged without
    // a K2_DestroyActor.
    auto deadEl = std::make_unique<coop::element::Prop>();
    deadEl->SetName("synth-reap-dead");
    deadEl->SetActor(deadActor, {});
    const coop::element::ElementId deadEid =
        PropMirrors().AllocAndInstall(std::move(deadEl), isHost);
    if (deadEid == coop::element::kInvalidId) {
        UE_LOGW("propreap_test: FAIL -- AllocAndInstall returned kInvalidId (Registry exhausted?)");
        return false;
    }
    // AllocAndInstall wrote the reverse entry at id assignment.
    MarkKnownKeyedProp(deadActor, R::SlotId{});
    MarkProcessedInit(deadActor, R::SlotId{});
    // The mark is read straight from the set: no object stands at the sentinel, so HasProcessedInit answers no for it.
    const auto initMarked = [deadActor] {
        std::lock_guard<std::mutex> lk(g_processedInitMutex);
        return g_processedInitActors.count(deadActor) > 0;
    };

    // The live control: a second synthetic local Element bound to a real live UObject (the first
    // live object that is not already a tracked prop), which the reaper must preserve; it is only
    // IsLiveAt-checked, never dereferenced, and cleaned up below.
    void* liveActor = nullptr;
    R::SlotId liveIdx;
    {
        const int32_t n = R::NumObjects();
        for (int32_t i = 0; i < n; ++i) {
            void* o = R::ObjectAt(i);
            if (o && R::IsLive(o) &&
                GetPropElementIdForActor(o) == coop::element::kInvalidId) {
                liveActor = o;
                liveIdx = R::SlotOf(o);
                break;
            }
        }
    }
    coop::element::ElementId liveEid = coop::element::kInvalidId;
    if (liveActor) {
        auto liveEl = std::make_unique<coop::element::Prop>();
        liveEl->SetName("synth-reap-live");
        liveEl->SetActor(liveActor, liveIdx);
        liveEid = PropMirrors().AllocAndInstall(std::move(liveEl), isHost);
        // AllocAndInstall wrote the reverse entry.
    }

    const coop::element::Element* deadNow = coop::element::Registry::Get().Get(deadEid);
    const bool preRegistered = deadNow && deadNow->GetActor() == deadActor && initMarked();
    if (!preRegistered) {
        UE_LOGW("propreap_test: FAIL -- synthetic dead Element not fully registered pre-reap");
        return false;
    }

    const size_t reaped = ReapDeadLocalPropElements(256);

    // The processed-Init entry is cleared synchronously by the reaper; the reverse entry clears at
    // the deferred flush (checked below with eidFreed).
    const bool initCleared = !initMarked();
    // The live control must survive; read before the cleanup below. Vacuously true only if no live
    // object was found (impossible in a live process).
    const bool livePreserved =
        (liveEid == coop::element::kInvalidId) ||
        (GetPropElementIdForActor(liveActor) == liveEid &&
         coop::element::Registry::Get().Get(liveEid) != nullptr);
    // The eid is freed only when the parked Element destructs: force the game-thread flush now (we
    // are on it) and re-check.
    coop::element::ElementDeleter::Get().Flush();
    // After the flush the dead Element's destructor has run: the eid is freed.
    const bool eidFreed = coop::element::Registry::Get().Get(deadEid) == nullptr;

    // Clean up the live control so no synthetic Element stays bound to a random live UObject.
    if (liveEid != coop::element::kInvalidId) {
        if (auto taken = PropMirrors().Take(liveEid))
            coop::element::ElementDeleter::Get().Enqueue(std::move(taken));
        coop::element::ElementDeleter::Get().Flush();
    }

    const bool pass = (reaped >= 1) && initCleared && eidFreed && livePreserved;
    UE_LOGI("propreap_test: forced-dead reap check %s -- reaped=%zu initCleared=%d eidFreed=%d livePreserved=%d (deadEid=%u, liveEid=%u, isHost=%d)",
            pass ? "PASS" : "FAIL", reaped, initCleared ? 1 : 0, eidFreed ? 1 : 0,
            livePreserved ? 1 : 0, deadEid, liveEid, isHost ? 1 : 0);
    return pass;
}

}  // namespace coop::prop_element_tracker
