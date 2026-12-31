// coop/props/prop_drop_intent.cpp -- see coop/props/prop_drop_intent.h for the design.

#include "coop/player/level_visit.h"
#include "coop/props/prop_drop_intent.h"

#include "coop/config/config.h"             // the throw arms' dev knobs
#include "coop/config/config_registry.h"
#include "coop/dev/container_route_census.h"   // IsEnabled -- the dev read of the last place spawn is kept only while it runs
#include "coop/dev/prop_birth_key_probe.h"   // the seam's key-timing and drain-exit instrumentation
#include "coop/element/registry.h"          // EidForActor (drain: tracked/mirror exclusion)
#include "coop/items/item_contents.h"        // a key another player's entry owns is refused at the drop
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"          // LocalHandActor (place detect: exclude the hand display)
#include "coop/object_content/content_dev.h"  // [dev] the reds of a new paper's birth
#include "coop/props/prop_echo_suppress.h"  // IsMirrorSpawn (exclude host-echo adopt spawns)
#include "coop/props/join_membership_sweep.h"// RecordSelfAuthored (a player's own prop is never divergence)
#include "coop/props/prop_lifecycle.h"      // IsPerPlayerPropClass (the host gate)
#include "coop/props/prop_record_awaits.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_spawn_authoring.h" // BirthIsPlayerAuthored (the spawn menu, the toolgun, the hacksaw, the pry)
#include "coop/props/prop_drive_rules.h"    // kRestVelCmS: the floor under which a spawn is written no velocity
#include "coop/props/prop_throw.h"          // ThrowSeqFor: the throw that launched a drained place
#include "coop/props/prop_wire_parity.h"    // PhysFlagsOf, the one builder of a live prop's flags
#include "coop/props/prop_element_tracker.h"// GetPropElementIdForActor
#include "coop/props/prop_key_index.h"  // a key on the wire to a live actor
#include "coop/props/container_writer_watch.h"   // TakeObjInFlight -- mark a container-extraction birth
#include "coop/props/container_birth.h"           // a thrown container's birth slice
#include "coop/session/world_load_episode.h"  // InEpisode (quiet during the join loadObjects churn)
#include "ue_wrap/core/call.h"                   // ParamFrame + Call (setKey on the host re-spawn)
#include "ue_wrap/core/class_resolve.h"          // the one class lookup, lookup-only for a client's name
#include "ue_wrap/core/cached_obj_ref.h"          // dev::LastClientPlaceSpawn
#include "ue_wrap/engine/engine.h"                 // BeginDeferredSpawn/FinishDeferredSpawn/SetActorScale3D
#include "ue_wrap/core/fname_utils.h"            // StringToFName
#include "ue_wrap/core/hot_path_guard.h"         // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/prop.h"                   // the prop lineage, key, name and parity-identity accessors
#include "ue_wrap/core/object_index.h"  // ClassByName -- the host's O(1) class resolve for a client's intent
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"            // profile::name::{GameplayStaticsClass,FinishSpawningActorFn,PropSetKeyFn}
#include "ue_wrap/desk/tape_caddy.h"            // IsReelClass whitelist + the Progress birth scalar
#include "ue_wrap/desk/phys_mods.h"             // IsModuleClass: a module the host makes
#include "ue_wrap/devices/serverbox.h"          // IsUpgradeClass whitelist
#include "coop/interactables/physmods_judge.h"  // MakingModule
#include "coop/interactables/physmods_sync.h"   // IsUnpanelledModuleClass whitelist
#include "coop/interactables/server_upgrade_sync.h"  // the refused take-out's reap
#include "coop/interactables/drive_payload_sync.h"  // NoteOwnDrive, NoteClientBrought: a drive a player brings into the world
#include "coop/interactables/drive_rack_sync.h"  // NoteClientPlaced: a drive box a client placed
#include "ue_wrap/desk/drive_chain.h"           // IsDriveClass whitelist
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"         // InstallPostHook (chains after host_spawn_watcher's)
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::prop_drop_intent {
namespace {

namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace PT = coop::prop_element_tracker;

// The throw arms' read of what the host gave a thrown copy at its spawn (|v| cm/s of the latest, 0 when none was written).
uint32_t g_launches = 0;
float    g_lastLaunch = 0.f;
// CLIENT: the place and drop intents sent so far (the seams drill waits on it rising after a drop).
uint32_t g_intentsSent = 0;
dev::AuthoredFn g_authoredObserver = nullptr;   // [dev] the bury drill's: told of each prop this client authors

// The consumers of the accepted births (SubscribeBirthAccepted); added once at install, game thread.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<BirthAcceptedFn> g_birthSubs;

UE_FACT_FN(kRowFinishSpawningActor, "prop_drop_intent", L"GameplayStatics", L"FinishSpawningActor", Declared);

std::atomic<coop::net::Session*> g_session{nullptr};
inline coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

// The client place-detection state, game thread only.
ue_wrap::facts::Resolved g_finishSpawnFn;  // GameplayStatics.FinishSpawningActor (resolved once)
bool  g_installed     = false;    // InstallPostHook done (chain once, not per tick)

struct PendingPlace {
    void*   actor = nullptr;
    R::SlotId idx;
    int     tries = 0;   // net-pump ticks waited for the loadData Key restore
    // True when this entry is the actor a container extraction just materialised (the
    // extraction-in-flight latch was live at enqueue). Admitted at drain as a host-authoritative
    // drop intent, since the client-extracted item's world actor is invisible to the host
    // otherwise (the fresh-birth whitelist covers only the births of a device's own items).
    bool    containerExtract = false;
    // True when a PLAYER's own spawn verb -- the spawn menu, the toolgun, the hacksaw or a pry -- was on the
    // stack at the finish (coop/props/prop_spawn_authoring). Admitted at drain as an ordinary drop
    // intent: the class is whatever the catalog offered, so no whitelist can name it, and the
    // authorship is what makes it shared-world state rather than the per-peer churn every other
    // unmarked birth here is. Read at the seam because that is the only moment the VM still holds
    // the calling frame.
    bool    playerSpawn = false;
};
std::vector<PendingPlace> g_pending;         // GT-only
ue_wrap::CachedObjRef g_lastPlace;           // GT-only; the most recent pending place spawn's actor (dev read only)
constexpr size_t kMaxPending  = 32;          // runaway backstop (a settled client rarely has >1 in flight)
constexpr int    kMaxKeyTries = 8;           // ~8 net-pump ticks (~64 ms) for the Key to restore, then give up

// The actors whose drop intent was sent and that have no element id yet; the oldest is overwritten. GT-only.
ue_wrap::CachedObjRef g_sent[kMaxPending];
size_t g_sentNext = 0;
void ForgetSent() {
    for (ue_wrap::CachedObjRef& ref : g_sent) ref.Reset();
    g_sentNext = 0;
}

// The park set: keys the client locally destroyed (a pickup) and may re-place. A bounded FIFO
// set: the keyed-destroy note inserts, a matching place consumes, overflow evicts the oldest.
// The invariant it guards: only author a drop intent for a key whose pickup destroy already
// crossed to the host (the host destroyed its copy), so the host re-spawn creates exactly one
// prop. The set and the FIFO hold exactly the same keys, and every insert, consume and evict
// touches both: a consume that dropped only the set desynced them, a re-parked same-key prop
// then had two FIFO copies, and after enough cycles the evict popped a stale copy and erased
// the live entry, so the place stopped syncing.
std::unordered_set<std::wstring> g_parkedKeys;   // GT-only
std::deque<std::wstring>         g_parkFifo;      // GT-only (eviction order); mirrors g_parkedKeys 1:1
constexpr size_t kMaxParked = 64;

// Remove a key from both containers (a consume, or any targeted un-park), preserving the
// mirror invariant.
void UnparkKey(const std::wstring& key) {
    if (g_parkedKeys.erase(key) == 0) return;   // not parked -> FIFO can't hold it either (invariant)
    for (auto it = g_parkFifo.begin(); it != g_parkFifo.end(); ++it) {
        if (*it == key) { g_parkFifo.erase(it); break; }   // at most ONE copy by the invariant
    }
}

// Fill a fixed-size wire short string (the key and class-name fields share the shape).
template <size_t N>
void FillWireStr(uint8_t& len, char (&data)[N], const std::wstring& s) {
    len = 0;
    for (size_t i = 0; i < s.size() && i < (N - 1); ++i) data[len++] = static_cast<char>(s[i]);
}

std::wstring WireToWide(const uint8_t len, const char* data, size_t cap) {
    std::wstring w;
    const size_t n = (len < cap) ? len : cap;
    w.reserve(n);
    for (size_t i = 0; i < n; ++i) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(data[i])));
    return w;
}

// The client finish-spawn post-hook: enqueue a fresh, untracked, non-echo keyed prop spawn in
// a settled session for place detection. Chains after the host spawn watcher's callback on
// the same UFunction, role-disjoint (that one is host-only, this client-only).
void OnClientFinishSpawn(void* /*context*/, void* /*srcObj*/, void* result) {
    // The probe's birth record comes before the session gates: the menu world's births after a quit
    // happen with no session, and they are what the pause-quit drill measures.
    if (coop::dev::prop_birth_key_probe::IsEnabled() && result && R::IsLive(result) &&
        ue_wrap::prop::IsDescendantOfProp(result))
        coop::dev::prop_birth_key_probe::NoteBirth(result);
    auto* s = LoadSession();
    if (!s || !s->connected()) return;
    if (s->role() != coop::net::Role::Client) return;      // host places broadcast via host_spawn_watcher
    // Was a player's own spawn verb on the stack? Asked FIRST, because it is the one question only
    // this instant can answer -- the VM's calling frame is gone by the drain -- and because it is
    // what exempts a birth from the load gates below.
    const bool playerAuthored = coop::prop_spawn_authoring::BirthIsPlayerAuthored(result);
    // The end condition: quiet during the load episode and the reconcile window's load-kind
    // segments (the join and reload bracket, whose spawn churn flooded this path; the mirror mark
    // below already scopes our own applies out). A mid-session bracket does not suppress: a
    // client's genuine place has no other delivery channel (the census express is host-only)
    // and the re-bracket sweep would doom it, so intent, host spawn, express, claim must flow.
    // The warning latch mirrors the destroy seam's.

    // A PLAYER-AUTHORED birth is exempt from both. They are a PROXY for "this is loader churn",
    // and authorship is the fact the proxy stood in for, so the proxy keeps its job for everything
    // else. Not an argument that a player cannot act here -- the episode runs to load-tail
    // quiescence, long after the player has a controller. It is that a deliberate creation is
    // never churn, and has no second delivery if dropped: the express is host-only, so a
    // suppressed one is lost for the session. Measured: the player's birth crossed while three
    // churn births in the following second were still refused.
    if (!playerAuthored) {
        if (coop::world_load_episode::InEpisode()) return;  // quiet during the join loadObjects churn
        if (coop::world_load_episode::InReconcileWindow() &&
            coop::world_load_episode::ReconcileWindowIsLoadKind()) {
            static uint32_t sWarned = 0;
            ++sWarned;
            if (sWarned <= 5 || (sWarned <= 100 && sWarned % 10 == 0) || sWarned % 100 == 0) {
                UE_LOGW("[PROP-DROP] client place-detection suppressed #%u (reconcile window, "
                        "kind=load -- bracket spawn churn; a genuine blind place would re-arrive "
                        "via rejoin)", sWarned);
            }
            return;
        }
    }
    void* actor = result;
    if (!actor || !R::IsLive(actor)) return;
    if (coop::prop_echo_suppress::IsMirrorSpawn(actor)) return;  // a host-authored mirror we adopt, not a place
    if (!ue_wrap::prop::IsDescendantOfProp(actor)) return;          // keyed Aprop_C lineage only
    if (coop::level_visit::InVisitedMap(actor)) return;             // a visited map's own prop, never a place
    if (PT::GetPropElementIdForActor(actor) != coop::element::kInvalidId) return;  // already tracked = not a fresh place
    // The hand-axis exclusion, the enqueue half (a fast path only, not load-bearing here: at
    // finish-spawn return the hold update has not yet written the holding actor, so the freshly
    // spawned hand view actor can pass this check; the drain-time re-check in Tick is the
    // authoritative one, the host spawn watcher's proven shape). The hand-axis test also covers
    // remote display mirrors.
    if (coop::hand_item::IsHandAxisActor(actor)) return;
    if (g_pending.size() >= kMaxPending) {
        UE_LOGW("[PROP-DROP] client pending-place cap %zu hit -- dropping %p", kMaxPending, actor);
        coop::dev::prop_birth_key_probe::NotePendingCapHit(actor);
        return;
    }
    // Was a container extraction in flight when this actor spawned? The extracted item's actor
    // materialises inside the take call, so the latch is live exactly here. Marks the entry as a
    // container-extraction birth, admitted at drain.
    const bool fromContainerExtract = coop::props::container_writer_watch::TakeObjInFlight();
    if (coop::dev::prop_birth_key_probe::IsEnabled()) {
        // The seam reading the probe exists for: is the Key there before any drain tick waits?
        coop::dev::prop_birth_key_probe::NoteEnqueue(
            actor, R::ClassNameOf(actor), ue_wrap::prop::GetInteractableKeyString(actor),
            fromContainerExtract);
    }
    if (coop::dev::container_route_census::IsEnabled()) g_lastPlace.Set(actor);   // the census drill's read, armed by its row only
    g_pending.push_back(PendingPlace{actor, R::SlotOf(actor), 0, fromContainerExtract,
                                     playerAuthored});
    if (fromContainerExtract)
        UE_LOGI("[PROP-DROP] CLIENT enqueued container-EXTRACT birth actor=%p (admitted at drain)", actor);
    if (playerAuthored) {
        // The mid-join answer (principle 8), and it is owed HERE rather than at the drain. The
        // divergence sweep dooms every live, unclaimed, in-universe keyed Aprop_C the host's
        // snapshot did not name -- which a prop this player made a moment ago is, until the host's
        // answer comes back. It is recorded as SELF-AUTHORED, not claimed: a claim is scoped to the
        // bracket now open and cleared when the next one opens, and a measured birth beat its
        // bracket by a second. Authorship is exact here and nowhere else -- an ambient birth
        // carries no mark, is never recorded, and is still swept, which is what keeps the client
        // adopting the host's world.
        coop::join_membership_sweep::RecordSelfAuthored(actor);
        UE_LOGI("[PROP-DROP] CLIENT enqueued PLAYER-AUTHORED birth actor=%p cls='%ls' "
                "(spawn menu, toolgun, hacksaw or a pry; admitted at drain, spared by the join sweep)",
                actor, R::ClassNameOf(actor).c_str());
    }
}

// Host: spawn the authoritative prop by key at the transform. Mirrors the spawn receiver's
// spawn-by-key (deferred begin, set the key, write the parity identity, finish) but does not
// mark it a mirror, so the host's own finish-spawn watcher catches it and broadcasts the
// authoritative spawn to every peer. Returns the spawned actor, or null.
// A nerf gun's dart, a plain prop of the row `nerfdart`, and the life prop_funGun_nerfgun_C gives one it fires.
constexpr float kDartLifeS = 300.f;
bool IsDart(const coop::net::PropDropIntentPayload& p) {
    return WireToWide(p.propName.len, p.propName.data, sizeof(p.propName.data)) == L"nerfdart";
}

void* HostSpawnPlacedProp(const coop::net::PropDropIntentPayload& p, const std::wstring& cls,
                          const std::wstring& key, uint8_t authorSlot) {
    // Host resolving a CLIENT's placed-prop class: lookup only, so a client's name never makes the host load and an
    // unknown class is an index miss.
    void* clsObj = ue_wrap::class_resolve::ResolveClass(cls.c_str(), ue_wrap::prop::PropFamily(),
                                                         ue_wrap::class_resolve::Load::LookupOnly).cls;
    if (!clsObj) {
        UE_LOGW("[PROP-DROP] HOST class '%ls' not found -- cannot spawn placed prop key='%ls'",
                cls.c_str(), key.c_str());
        return nullptr;
    }
    // The lineage gate, on the CLASS, before anything is spawned. This author is the one place a
    // client names a class the host then constructs, and the spawn-menu door widened its firing
    // set from four whitelisted lineages to the whole prop catalog -- so what the wire may name
    // has to be stated here rather than left to the callers. Prop lineage is the whole of it: the
    // parity write below already assumes it, the intent kinds are all prop lanes, and a creature
    // or event class arriving on this lane would run an unrelated begin-play on the host's world.
    // A client cannot reach this with a non-prop class through any built door; refusing is for the
    // wire, which is not a door.
    if (!ue_wrap::prop::IsClassDescendantOfProp(clsObj)) {
        UE_LOGW("[PROP-DROP] HOST refusing spawn intent from slot=%u: class '%ls' is not prop "
                "lineage (key='%ls')", authorSlot, cls.c_str(), key.c_str());
        return nullptr;
    }
    // Prop lineage is necessary and not sufficient. A per-player class (the inventory container, which
    // is one actor per peer by design) is one the host's own express refuses to broadcast. Spawned from
    // a wire intent the host would construct it and then never express it -- one silent actor per
    // packet, accumulating in its world with nothing to retire it. A client reaches it through
    // no built door; this states it for the wire, which is not a door.
    if (coop::prop_lifecycle::IsPerPlayerPropClass(cls)) {
        UE_LOGW("[PROP-DROP] HOST refusing spawn intent from slot=%u: class '%ls' is per-player "
                "-- the host would build it and never express it (key='%ls')",
                authorSlot, cls.c_str(), key.c_str());
        return nullptr;
    }
    const ue_wrap::FVector  loc{p.locX, p.locY, p.locZ};
    const ue_wrap::FRotator rot{p.rotPitch, p.rotYaw, p.rotRoll};
    // A module made here may touch a module slot inside this spawn, before it has an id.
    const coop::physmods_judge::MakingModule making(ue_wrap::phys_mods::EnsureResolved() &&
                                                    ue_wrap::phys_mods::IsModuleClass(clsObj));
    void* actor = E::BeginDeferredSpawn(clsObj, loc, rot);
    if (!actor) {
        UE_LOGW("[PROP-DROP] HOST BeginDeferredSpawn('%ls') failed", cls.c_str());
        return nullptr;
    }
    // Set the key before finishing: the init inside the finish spawn's construction script mints
    // a fresh key unless one is already set, and writing our wire key first keeps the cross-peer
    // identity. The setter is resolved on the prop base class (its declaring class) and cached,
    // as the spawn receiver does: the function lookup is exact-owner with no superclass climb,
    // so a leaf-class resolve missed every subclass that does not redeclare the setter, and the
    // host spawn then auto-minted a key unequal to the client's, an identity split and a
    // host-side duplicate. Every wire class reaching here is prop lineage (the intent author
    // gates on it), so the base's setter is a valid member call on the spawned actor.
    static void* s_setKeyFn = nullptr;
    if (!s_setKeyFn) {
        if (void* propBase = R::FindClass(P::name::PropClass))
            s_setKeyFn = R::FindFunction(propBase, P::name::PropSetKeyFn);
    }
    void* setKeyFn = s_setKeyFn;
    if (setKeyFn) {
        const R::FName kf = ue_wrap::fname_utils::StringToFName(key);
        if (kf.ComparisonIndex != 0) {
            ue_wrap::ParamFrame sk(setKeyFn);
            if (!sk.SetRaw(L"Key", &kf, sizeof(kf)) || !ue_wrap::Call(actor, sk)) {
                UE_LOGW("[PROP-DROP] HOST setKey('%ls') failed on '%ls'", key.c_str(), cls.c_str());
            }
        }
    } else {
        UE_LOGW("[PROP-DROP] HOST setKey UFunction not found on '%ls' -- prop will auto-mint a Key", cls.c_str());
    }
    // The single-player parity identity (the props-table name and the static,
    // remove-without-respawn, frozen and sleep flags) before finishing: the init resolves the
    // true mesh, mass and collision from the name (empty gives the default white cube).
    if (ue_wrap::prop::IsDescendantOfProp(actor)) {
        const std::wstring nameW = WireToWide(p.propName.len, p.propName.data, sizeof(p.propName.data));
        R::FName nameRow{0, 0};
        if (!nameW.empty() && nameW != L"None") nameRow = ue_wrap::fname_utils::StringToFName(nameW);
        namespace pf = coop::net::propspawn_flags;
        ue_wrap::prop::WriteSpParityIdentity(
            actor, nameRow,
            (p.physFlags & pf::kStatic) != 0,
            (p.physFlags & pf::kRemoveWOrespawn) != 0,
            (p.physFlags & pf::kFrozen) != 0,
            (p.physFlags & pf::kSleep) != 0);
    }
    // No mirror mark: the host finish-spawn watcher must see this and broadcast it.
    if (!E::FinishDeferredSpawn(actor, loc, rot)) {
        UE_LOGW("[PROP-DROP] HOST FinishDeferredSpawn('%ls') failed", cls.c_str());
        return nullptr;
    }
    // Scale is a runtime transform (the deferred begin takes location and rotation only); apply
    // it after finishing and before the next-tick drain re-reads the scale for the broadcast.
    if (p.scaleX > 0.001f || p.scaleY > 0.001f || p.scaleZ > 0.001f) {
        // Clamped, because a scale is the one field on this intent a client can make absurd with
        // no other consequence to itself: the lane reads the client's own actor, so an honest
        // value is whatever the game gave it, and the bound only has to be past anything the game
        // does. Client-scoped by the project's rule -- the host's own spawns never come through
        // here.
        constexpr float kMaxScale = 100.0f;
        auto clamp = [](float v) { return v < 0.f ? 0.f : (v > kMaxScale ? kMaxScale : v); };
        E::SetActorScale3D(actor, ue_wrap::FVector{clamp(p.scaleX), clamp(p.scaleY), clamp(p.scaleZ)});
    }
    // The thrower's velocity at the drain, already clamped by the receiver: the copy leaves the host's hand-off in
    // the arc the thrower's does. Written only above the rest floor (a place carries about zero and writes nothing)
    // and only for a body the flags leave simulating.
    {
        namespace pf = coop::net::propspawn_flags;
        const float speedSq = p.linVel[0] * p.linVel[0] + p.linVel[1] * p.linVel[1] + p.linVel[2] * p.linVel[2];
        const float rest = coop::prop_drive_rules::kRestVelCmS;
        if (p.throwSeq != 0) {
            ++g_launches;
            g_lastLaunch = 0.f;
        }
        if (speedSq > rest * rest && !(p.physFlags & (pf::kStatic | pf::kFrozen | pf::kSleep))) {
            E::SetActorRootPhysicsVelocity(actor, ue_wrap::FVector{p.linVel[0], p.linVel[1], p.linVel[2]},
                                           ue_wrap::FVector{p.angVel[0], p.angVel[1], p.angVel[2]});
            if (p.throwSeq != 0) g_lastLaunch = std::sqrt(speedSq);
            UE_LOGI("[PROP-DROP] HOST gave the spawn the thrower's velocity (%.0f,%.0f,%.0f) |v|=%.0f cm/s throw seq %u",
                    p.linVel[0], p.linVel[1], p.linVel[2], std::sqrt(speedSq), static_cast<unsigned>(p.throwSeq));
        }
    }
    // The prop's own save record, if the author's copy is already here. It usually is not -- it
    // rides behind this intent in the same FIFO -- and then it lands on this actor by Key once the
    // actor is indexed, which is what makes the store keyed by identity rather than by actor.
    // Until then this key is AWAITED: the host has just spawned a class-default copy, and
    // publishing that as canonical would overwrite the author's real state on the author's own
    // machine. The wait is set before a parked record applies, so a class gate asked from the park
    // finds the author's wait, and the record's land clears it and publishes what the host then holds.
    // A client's new drawable paper sends none: the host's own record is the one, from its birth on.
    if (!(p.birthFlags & coop::net::drop_birth::kNoRecord) || !ue_wrap::notebook::IsDrawablePaper(actor))
        coop::prop_record_awaits::ExpectRecordFor(actor, key, authorSlot);
    coop::prop_save_data::ApplyParked(actor, key);
    // A container's contents are not in its record: they come as the author's birth slice.
    coop::props::container_birth::ExpectBirthSlice(actor, authorSlot);
    return actor;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed) return;

    // Throttle a retry while GameplayStatics does not resolve.
    static int s_retry = 0;
    if (s_retry > 0) { --s_retry; return; }

    if (!g_finishSpawnFn) {
        void* gsCls = R::FindClass(P::name::GameplayStaticsClass);
        if (!gsCls) { s_retry = 60; return; }
        g_finishSpawnFn = ue_wrap::facts::Resolve(kRowFinishSpawningActor);
        if (!g_finishSpawnFn) {
            UE_LOGW("prop_drop_intent: FinishSpawningActor UFunction not found -- client place-detect disabled");
            g_installed = true;  // permanent give-up (don't re-walk every tick)
            return;
        }
    }
    if (ue_wrap::ufunction_hook::InstallPostHook(g_finishSpawnFn, &OnClientFinishSpawn)) {
        UE_LOGI("prop_drop_intent: FinishSpawningActor post-hook installed (client place -> host DROP INTENT)");
    } else {
        UE_LOGW("prop_drop_intent: FinishSpawningActor post-hook FAILED (hook table full?) -- client place-detect off");
    }
    g_installed = true;
}

void Tick(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::Tick");
    if (g_pending.empty()) return;
    if (!session || !session->connected() || session->role() != coop::net::Role::Client) {
        // Tally these before dropping them: an entry discarded here is one the seam accepted and
        // never resolved, and a count of enqueues that does not balance against the exits cannot
        // say which bound lost a prop.
        for (const PendingPlace& e : g_pending)
            coop::dev::prop_birth_key_probe::NoteDrainExit(e.actor, "session-gone", e.tries,
                                                           std::wstring());
        g_pending.clear();
        ForgetSent();
        return;
    }
    std::vector<PendingPlace> keep;
    namespace probe = coop::dev::prop_birth_key_probe;
    for (PendingPlace& e : g_pending) {
        if (!e.actor || !R::IsLiveAt(e.actor, e.idx)) {                          // died before drain
            probe::NoteDrainExit(e.actor, "died-before-drain", e.tries, std::wstring());
            continue;
        }
        if (coop::element::Registry::Get().EidForActor(e.actor) != coop::element::kInvalidId) { // got tracked/bound
            probe::NoteDrainExit(e.actor, "already-tracked", e.tries, std::wstring());
            continue;
        }
        if (coop::prop_echo_suppress::IsMirrorSpawn(e.actor)) {                       // marked as a mirror since -> not a place
            probe::NoteDrainExit(e.actor, "late-echo", e.tries, std::wstring());
            continue;
        }
        // The drain-time hand-axis re-check: the enqueue-time check runs before the hold update
        // writes the holding actor (the host spawn watcher documents this window and excludes at
        // drain for the same reason). Without it a hold-to-pick-up's hand view husk, carrying the
        // item's parked key, authors a false drop intent: the host spawns a duplicate world prop
        // while the item is still in the player's hand, and the park is consumed. Drop the entry
        // permanently.
        if (coop::hand_item::IsHandAxisActor(e.actor)) {
            probe::NoteDrainExit(e.actor, "hand-axis-drop", e.tries, std::wstring());
            continue;
        }
        std::wstring key = ue_wrap::prop::GetInteractableKeyString(e.actor);
        if (key.empty() || key == L"None") {
            // The key is not restored yet (the load runs after the finish). Re-defer a few ticks.
            if (++e.tries <= kMaxKeyTries) keep.push_back(e);
            else probe::NoteDrainExit(e.actor, "key-wait-expired", e.tries, std::wstring());
            continue;
        }
        probe::NoteKeyReadable(e.actor, e.tries);
        const bool parked = (g_parkedKeys.find(key) != g_parkedKeys.end());
        // The fresh births. A client's fresh prop spawn never broadcasts (the lifecycle's client
        // skip), so a caddy or reel-box eject on a client is a local-only ghost; an unparked
        // reel-class pending entry here is that birth (mirrors are excluded by the mirror mark above,
        // tracked actors by the eid check, and the actor already carries the key the init minted
        // inside the finish spawn). Author it host-side via the eject intent, the same spawn
        // author, class-whitelisted at the host. The whitelist widens to the modules no panel takes (a
        // panel's own are asked of the host and made there), to drives (a take that stays in the world, a
        // cheat's spawn; the row goes to the host from drive_payload_sync once the echo binds the drive,
        // so no birth scalar is needed), to floppy discs and to the upgrade a server box's take-out hands
        // the player.
        //
        // The disc is the one that is NOT born into a hand: a device's eject drops it in the world
        // at the slot's mouth. It needs the whitelist because the park below covers only a disc
        // this same client put into that device, and an eject reaches every other case.
        const bool isDiscBirth = ue_wrap::floppy_disc::EnsureResolved() &&
                                 ue_wrap::floppy_disc::IsDiscClass(R::ClassOf(e.actor));
        // An upgrade's birth that reaches here is a world birth too: one the take-out hands over dies inside the
        // pickup, so what comes is the one a full hand left at the player, and it falls where it is.
        const bool isUpgradeBirth = ue_wrap::serverbox::IsUpgradeClass(R::ClassOf(e.actor));
        // A torn notebook page is spawned by ui_notebook's graph, not by a player drop verb. It still
        // needs the host-authoritative keyed-prop birth route or it exists only for the client that
        // tore it out. Like a menu prop and unlike a freshBirth it is not born into a hand: it falls
        // where it was torn, so it goes as an ordinary drop intent and its host copy is not put to sleep.
        // A pencil makes a drawable paper of a sheet the same way (prop_pencil_C's use), and no other route bears one unparked.
        const bool isNewPaper = !parked && !e.containerExtract && !e.playerSpawn && !coop::object_content::dev::Red().newBirthOff &&
                                ue_wrap::notebook::IsDrawablePaper(e.actor);
        const bool isNotebookSheet = isNewPaper || ue_wrap::notebook::IsNotebookSheet(e.actor);
        const bool freshBirth = !parked &&
            (isDiscBirth ||
             (ue_wrap::tape_caddy::EnsureResolved() &&
              ue_wrap::tape_caddy::IsReelClass(R::ClassOf(e.actor))) ||
             coop::physmods_sync::IsUnpanelledModuleClass(R::ClassOf(e.actor)) ||
             (ue_wrap::drive_chain::EnsureResolved() &&
              ue_wrap::drive_chain::IsDriveClass(R::ClassOf(e.actor))) ||
             isUpgradeBirth);
        // A container-extraction birth is admitted too: the client's take materialises the
        // extracted item as a world actor, and without this the fresh-birth whitelist (the devices' own
        // items only) drops it at drain and the item never reaches the host's world. The host's
        // duplicate guard keeps the intent safe.
        //
        // And a PLAYER-AUTHORED birth, the spawn menu, the toolgun, the hacksaw and the pry. It cannot be a class row:
        // the menu is the whole catalog, and every class on it is also what the world's own
        // spawners, morphs and impacts make for themselves. What admits it is the authorship the
        // seam read off the VM's calling frame, which the world's own births do not carry. It is
        // NOT a freshBirth: that kind means a device put an item in a hand and sleeps the host's
        // copy, while a menu prop is dropped in the world at the player's aim and must fall on the
        // host exactly as it falls here -- the transform block below sends its real physics state.
        if (!parked && !freshBirth && !e.containerExtract && !e.playerSpawn && !isNotebookSheet) {
            probe::NoteDrainExit(e.actor, "not-a-place-nor-whitelisted-birth", e.tries, key);
            continue;
        }
        // No position to place it by: a failed read is a dispatch that faulted, which a later tick
        // repeats, so the entry goes. Both reads come before the birth notes below.
        ue_wrap::FVector loc{};
        if (!ue_wrap::engine::TryGetActorLocation(e.actor, loc)) {
            probe::NoteDrainExit(e.actor, "location-unread", e.tries, key);
            continue;
        }
        ue_wrap::FRotator rot{};
        if (!ue_wrap::engine::TryGetActorRotation(e.actor, rot)) {
            probe::NoteDrainExit(e.actor, "rotation-unread", e.tries, key);
            continue;
        }
        // Author the host-authoritative spawn intent (a place, or a fresh birth).
        coop::net::PropDropIntentPayload p{};
        const std::wstring cls = R::ClassNameOf(e.actor);
        FillWireStr(p.className.len, p.className.data, cls);
        FillWireStr(p.key.len, p.key.data, key);
        namespace pf = coop::net::propspawn_flags;
        if (ue_wrap::prop::IsDescendantOfProp(e.actor)) {
            const std::wstring nm = ue_wrap::prop::GetPropNameString(e.actor);
            FillWireStr(p.propName.len, p.propName.data, nm);
            p.physFlags = coop::prop_wire_parity::PhysFlagsOf(e.actor);  // the host reads its four identity bits
        }
        if (freshBirth) {
            // Born asleep on the host (no free fall; the held-prop pose stream takes over) -- for
            // the three lineages that are born INTO A HAND. A disc is not: its device drops it at
            // the slot's mouth with nobody holding it, and a sleeping host copy would park in mid
            // air while the client's own copy fell, and then drag the client's back up the moment
            // the pose stream took over. It falls on the host, which is the peer that owns it.
            // Not a clearing: the transform block above reads the prop's real physics state, so a
            // disc that has already come to rest during the key wait still crosses asleep, which
            // is where it is.
            if (!isDiscBirth && !isUpgradeBirth) p.physFlags |= pf::kSleep;
        }
        // A data drive this player brought into the world, born here or put back by any route, carries its row in its
        // data slot, which only this copy has: its row goes to the host once the host's echo binds it.
        if (ue_wrap::drive_chain::IsDriveClass(R::ClassOf(e.actor)))
            coop::drive_payload_sync::NoteOwnDrive(e.actor);
        // The root's velocity now, a tick or more after the place or the throw spawned it: the host spawns the
        // copy with it, so the copy leaves the host's hand-off in the arc the thrower's does. A throw's sequence
        // (prop_throw) says the game's own throw launched it; a place carries none.
        {
            ue_wrap::FVector lin{}, ang{};
            if (ue_wrap::engine::GetActorRootPhysicsVelocity(e.actor, lin, ang)) {
                p.linVel[0] = lin.X; p.linVel[1] = lin.Y; p.linVel[2] = lin.Z;
                p.angVel[0] = ang.X; p.angVel[1] = ang.Y; p.angVel[2] = ang.Z;
            }
            p.throwSeq = coop::prop_throw::ThrowSeqFor(e.actor);
            // The throw arms' dev knobs: a red that sends the thrown prop's intent with no velocity, and a forged
            // multiple of it for the clamp arm.
            static const bool s_noVel = coop::config::ResolveFlag(coop::config_registry::rows::container_throw_no_velocity);
            static const long s_scale = coop::config::ResolveInt(coop::config_registry::rows::container_throw_scale);
            if (p.throwSeq != 0 && s_noVel) {
                for (float& v : p.linVel) v = 0.f;
                for (float& v : p.angVel) v = 0.f;
            } else if (p.throwSeq != 0 && s_scale > 1) {
                for (float& v : p.linVel) v *= static_cast<float>(s_scale);
                for (float& v : p.angVel) v *= static_cast<float>(s_scale);
            }
        }
        const auto scl = ue_wrap::engine::GetActorScale3D(e.actor);
        p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
        p.rotPitch = ue_wrap::NormalizeAxis(rot.Pitch);
        p.rotYaw   = ue_wrap::NormalizeAxis(rot.Yaw);
        p.rotRoll  = ue_wrap::NormalizeAxis(rot.Roll);
        p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
        // A new paper's record holds its place in THIS save's list of drawings. On the host that place is another paper's, whose
        // drawing the next save would lose: no record goes, and the host's copy takes a place of the host's own.
        const bool recordless = isNewPaper && !coop::object_content::dev::Red().newRecordSent;
        if (recordless) p.birthFlags |= coop::net::drop_birth::kNoRecord;
        // The gun gives its dart its life after the spawn, and the host ends the prop for all: its copy takes the same life.
        if (IsDart(p) && ue_wrap::engine::ActorLifeSpanLeft(e.actor) > 0.f) p.birthFlags |= coop::net::drop_birth::kShotDart;
        const bool sent = session->SendReliable(freshBirth ? coop::net::ReliableKind::ReelEjectIntent
                                                           : coop::net::ReliableKind::PropDropIntent,
                                                &p, sizeof(p));
        if (sent && !freshBirth) {
            ++g_intentsSent;   // only an intent the session took: a refused send is no announce to wait for
            g_sent[g_sentNext].Set(e.actor);
            g_sentNext = (g_sentNext + 1) % kMaxPending;
        }
        // The prop's own save record behind the intent, same lane, same FIFO: the host respawns
        // this prop from the intent and would otherwise author a class-default copy -- a blank
        // tape, an empty disc -- and broadcast that as truth.
        static const bool s_recordWithheld = coop::config::ResolveFlag(coop::config_registry::rows::drop_record_withheld);
        if (!s_recordWithheld && !recordless) coop::prop_save_data::Publish(session, e.actor, key);   // [dev] the row: the intent alone
        // And a container's contents, which its record does not carry, once the host's echo binds it.
        coop::props::container_birth::NoteAuthoredBirth(e.actor);
        if (parked) UnparkKey(key);   // consume from BOTH the set AND the FIFO (mirror invariant)
        // The claim, for every entry that was not claimed at the seam: this prop is now named on
        // the wire, so the join sweep must not doom it while the host's answer is in flight. A
        // player-authored birth claimed itself at the seam; claiming twice is a set insert.
        coop::join_membership_sweep::RecordClaimIfTracking(e.actor);
        if (g_authoredObserver) g_authoredObserver(e.actor);   // [dev] the bury drill's red
        probe::NoteDrainExit(e.actor,
                             freshBirth     ? "authored-fresh-birth"
                             : e.playerSpawn ? "authored-player-spawn"
                             : isNotebookSheet ? "authored-notebook-sheet"
                                             : "authored-drop-intent",
                             e.tries, key);
        UE_LOGI("[PROP-DROP] CLIENT authored %s key='%ls' cls='%ls' name='%ls' loc=(%.1f,%.1f,%.1f) drain |v|=%.1f cm/s throw seq %u%s",
                freshBirth     ? "FRESH-BIRTH intent"
                : e.playerSpawn ? "PLAYER-SPAWN intent"
                : isNotebookSheet ? "NOTEBOOK-SHEET intent"
                                : "drop intent",
                key.c_str(), cls.c_str(),
                WireToWide(p.propName.len, p.propName.data, sizeof(p.propName.data)).c_str(),
                p.locX, p.locY, p.locZ,
                std::sqrt(p.linVel[0] * p.linVel[0] + p.linVel[1] * p.linVel[1] + p.linVel[2] * p.linVel[2]),
                static_cast<unsigned>(p.throwSeq),
                !coop::prop_save_data::Covers(e.actor) ? "" : recordless ? " no record" : s_recordWithheld ? " record withheld" : " +record");
    }
    g_pending.swap(keep);
}

bool DropWouldBeSuppressed() {
    namespace WLE = coop::world_load_episode;
    return WLE::InEpisode() || (WLE::InReconcileWindow() && WLE::ReconcileWindowIsLoadKind());
}

void NoteClientKeyedDestroy(const std::wstring& key) {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::NoteClientKeyedDestroy");
    if (key.empty() || key == L"None") return;
    if (g_parkedKeys.insert(key).second) {
        g_parkFifo.push_back(key);
        while (g_parkFifo.size() > kMaxParked) {
            coop::dev::prop_birth_key_probe::NoteParkEvict(g_parkFifo.front());
            g_parkedKeys.erase(g_parkFifo.front());
            g_parkFifo.pop_front();
        }
    }
}

ThrowState StateOf(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::StateOf");
    if (!actor) return ThrowState::None;
    for (const PendingPlace& e : g_pending)
        if (e.actor == actor && R::IsLiveAt(e.actor, e.idx)) return ThrowState::Queued;
    for (ue_wrap::CachedObjRef& ref : g_sent) {
        if (!ref.Is(actor)) continue;   // a dead actor's entry matches nothing
        if (coop::element::Registry::Get().EidForActor(actor) == coop::element::kInvalidId) return ThrowState::Sent;
        ref.Reset();
        break;
    }
    return ThrowState::None;
}

bool SubscribeBirthAccepted(BirthAcceptedFn fn) {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::SubscribeBirthAccepted");
    if (!fn) return false;
    for (size_t i = 0; i < g_birthSubs.size(); ++i)
        if (g_birthSubs[i] == fn) return true;
    g_birthSubs.push_back(fn);
    return true;
}

namespace {

// The host's apply of one intent: the bounds, the dup guard, the spawn, and the announce of an accepted birth. `source` says
// which handler took the message; the apply is the same author for both.
void ApplyIntent(coop::net::Session& session, const coop::net::PropDropIntentPayload& sent, uint8_t senderSlot,
                 BirthSource source) {
    UE_ASSERT_GAME_THREAD(source == BirthSource::ReelEject ? "prop_drop_intent::OnReelEjectIntent"
                                                           : "prop_drop_intent::OnPropDropIntent");
    if (session.role() != coop::net::Role::Host) return;   // host-authoritative (router also gates)
    // The velocity meets the throw bounds before the spawn is written it: clamped, or the intent refused when a float is not finite.
    coop::net::PropDropIntentPayload p = sent;
    if (!coop::prop_throw::JudgeDropIntent(p, senderSlot)) return;
    const std::wstring cls = WireToWide(p.className.len, p.className.data, sizeof(p.className.data));
    const std::wstring key = WireToWide(p.key.len, p.key.data, sizeof(p.key.data));
    if (key.empty() || key == L"None" || cls.empty()) {
        UE_LOGW("[PROP-DROP] HOST drop intent from slot=%u missing key/class -- dropping", senderSlot);
        return;
    }
    // A key another player's item entry owns is no item of the sender's to put into the world (the ledger says why, once).
    if (coop::item_contents::RefusesDrop(senderSlot, key)) return;
    // The duplicate guard: if the host somehow still has this key live (the grab destroy did not
    // cross), do not spawn a second one. The park-set invariant normally guarantees the host has
    // no copy here.
    if (coop::prop_key_index::Find(key)) {
        UE_LOGW("[PROP-DROP] HOST already has key='%ls' live -- skip drop-intent re-spawn (no dup)", key.c_str());
        return;
    }
    void* actor = HostSpawnPlacedProp(p, cls, key, senderSlot);
    if (actor && (p.birthFlags & coop::net::drop_birth::kShotDart) && IsDart(p)) E::SetActorLifeSpan(actor, kDartLifeS);
    // A data drive the client brought in: its row, which only that client has, is the one the host takes for it.
    if (actor) coop::drive_payload_sync::NoteClientBrought(actor, senderSlot);
    // A drive box the client placed (taken out of its inventory, its key parked at the pocket): the rack lane's restore.
    if (actor) coop::drive_rack_sync::NoteClientPlaced(actor, key);
    if (actor) {
        UE_LOGI("[PROP-DROP] HOST spawned client-placed prop key='%ls' cls='%ls' slot=%u at (%.1f,%.1f,%.1f) throw seq %u "
                "-- FinishSpawn watcher broadcasts it this tick",
                key.c_str(), cls.c_str(), senderSlot, p.locX, p.locY, p.locZ, static_cast<unsigned>(p.throwSeq));
        // A thrown prop is elected its thrower's syncer where the watcher would open the birth coast, once the spawn has its
        // element id (coop/props/prop_throw.h).
        const float at[3] = {p.locX, p.locY, p.locZ};
        if (p.throwSeq != 0) coop::prop_throw::NoteMark(key, senderSlot, p.throwSeq, at);
        // The seams drill's red arm (never set): the birth is not announced.
        static const bool redSkips = coop::config::ResolveEnum(coop::config_registry::rows::seams_red) == "drop";
        if (redSkips) return;
        for (size_t i = 0; i < g_birthSubs.size(); ++i) g_birthSubs[i](senderSlot, source, key, cls, actor);
    }
}

}  // namespace

void OnPropDropIntent(coop::net::Session& session, const coop::net::PropDropIntentPayload& sent, uint8_t senderSlot) {
    ApplyIntent(session, sent, senderSlot, BirthSource::DropIntent);
}

void OnReelEjectIntent(coop::net::Session& session, const coop::net::PropDropIntentPayload& p,
                       uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::OnReelEjectIntent");
    if (session.role() != coop::net::Role::Host) return;
    // The client fresh-birth author, class-whitelisted: reels (the caddy eject), the modules no panel
    // takes, drives, floppy discs and server upgrades (a box's take-out). Not a general
    // client-spawn door; any other class here is a protocol violation, dropped.
    const std::wstring cls = WireToWide(p.className.len, p.className.data, sizeof(p.className.data));
    // Host resolving a CLIENT's eject class: lookup only (a client's name never makes the host load).
    void* clsObj = ue_wrap::class_resolve::ResolveClass(cls.c_str(), ue_wrap::prop::PropFamily(),
                                                         ue_wrap::class_resolve::Load::LookupOnly).cls;
    const bool isReel = clsObj && ue_wrap::tape_caddy::EnsureResolved() &&
                        ue_wrap::tape_caddy::IsReelClass(clsObj);
    const bool isModule = clsObj && coop::physmods_sync::IsUnpanelledModuleClass(clsObj);
    const bool isDrive = clsObj && ue_wrap::drive_chain::EnsureResolved() &&
                         ue_wrap::drive_chain::IsDriveClass(clsObj);
    const bool isDisc = clsObj && ue_wrap::floppy_disc::EnsureResolved() &&
                        ue_wrap::floppy_disc::IsDiscClass(clsObj);
    // A server box's take-out hands the player a new upgrade, born into the hand like a module.
    const bool isServerUpg = clsObj && ue_wrap::serverbox::IsUpgradeClass(clsObj);
    if (!isReel && !isModule && !isDrive && !isDisc && !isServerUpg) {
        UE_LOGW("[PROP-DROP] HOST birth intent from slot=%u rejected: class '%ls' not whitelisted",
                senderSlot, cls.c_str());
        return;
    }
    // An upgrade a refused take-out handed over is reaped here (the server upgrade sync logs).
    if (isServerUpg && coop::server_upgrade_sync::HostShouldReapUpgradeBirth(senderSlot)) return;
    // Drive births are authored normally; a denied rack-take ghost is reaped when its row arrives, by the row's
    // hash (drive_payload_sync).
    // An eject is born in a hand or at a device's mouth and is never thrown: its velocity and throw sequence are
    // zeroed before the shared apply, so it is never given a velocity and never elects a syncer.
    coop::net::PropDropIntentPayload birth = p;
    for (float& v : birth.linVel) v = 0.f;
    for (float& v : birth.angVel) v = 0.f;
    birth.throwSeq = 0;
    ApplyIntent(session, birth, senderSlot, BirthSource::ReelEject);  // same author: dup-guard + HostSpawnPlacedProp
}

void Reset() {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::Reset");
    // The drain's session gate normally empties this first; anything still here reached teardown
    // unresolved, and the tally says so rather than losing it.
    for (const PendingPlace& e : g_pending)
        coop::dev::prop_birth_key_probe::NoteDrainExit(e.actor, "reset-dropped", e.tries,
                                                       std::wstring());
    g_pending.clear();
    ForgetSent();
    g_parkedKeys.clear();
    g_parkFifo.clear();
    g_lastPlace.Reset();
}

namespace dev {
void SetAuthoredObserver(AuthoredFn fn) { g_authoredObserver = fn; }
void* LastClientPlaceSpawn() { return g_lastPlace.Get(); }
uint32_t LaunchesApplied() { return g_launches; }
uint32_t IntentsSent() { return g_intentsSent; }
float LastAppliedLaunch() { return g_lastLaunch; }
}  // namespace dev

}  // namespace coop::prop_drop_intent
