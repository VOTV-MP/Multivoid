// coop/creatures/npc_world_enum.cpp -- see the header. The host's enrolment of creatures and
// world actors: the deferred-spawn catch and the level-load pass over the world's creatures, that pass
// and the drain's creatures funnelled into one enrol body (an Npc Element, the bound actor, the reverse
// map, the spawn's broadcast), the drain's world actors into the world-actor lane's. The two
// pieces of host-side npc_sync state this needs (the host-sync-disabled gate and the
// actor-to-eid reverse-map insert) go through npc_sync's public accessors; the NPC Element store
// is the shared mirror manager singleton.

#include "coop/creatures/npc_world_enum.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/creature_class.h"
#include "coop/creatures/slapper_target.h"
#include "coop/world/shared_births.h"  // IsShared, and OwnOf: the births each player's game makes for itself
#include "coop/dev/births_red.h"             // [dev] the drill's red arm
#include "coop/dev/rng_roll_census.h"        // channel (a): the spawns the lane does not enrol
#include "coop/player/level_visit.h"         // InVisitedMap: a visitor's creature is its own
#include "coop/element/element_deleter.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/npc.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/creatures/kerfur_entity.h"  // reserve the stable kerfur id when a kerfur NPC is registered
#include "coop/creatures/npc_sync.h"
#include "npc_mirror_families.h"  // MeshTurns: the word an element keeps from its bind
#include "creature_show_looks.h"  // HiddenOnHost
#include "coop/world/world_actor_sync.h"  // HostEnroll: the drain's world actors
#include "ue_wrap/engine/engine.h"   // TryGetActorLocation / TryGetActorRotation
#include "ue_wrap/actors/kerfur.h"   // HasSaveKey -- the walk's savePersisted gate
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"      // creature class names (the red arms)
#include "ue_wrap/core/ufunction_hook.h"   // the spawn-catch thunk
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace coop::npc_world_enum {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

UE_FACT_FN(kRowBeginDeferredSpawn, "npc_world_enum", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass",
           Declared);

// The single host and mirror NPC set, the same singleton the other NPC files wrap.
using coop::element::NpcMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// The one enrol body: allocate, bind, reverse-map, reserve a kerfur id where applicable, and
// broadcast the spawn when connected, for an untracked live NPC actor. `skipSlot` is the peer slot
// the broadcast leaves out (the joiner whose connect broadcast carries the spawn), -1 for none.
// Returns the eid, or the invalid id on failure (logged). The caller has verified live,
// allowlisted and untracked. Game thread.
coop::element::ElementId EnrollUntrackedNpcActor(void* obj, const std::wstring& clsName,
                                                 bool savePersisted, const char* logTag,
                                                 int skipSlot,
                                                 ue_wrap::FVector* outLoc = nullptr) {
    auto* s = coop::npc_sync::GetSession();
    if (!s) return coop::element::kInvalidId;
    // An NPC whose location or rotation cannot be read is not enrolled, before any element is made
    // for it: the read failing is a dispatch that faulted, so no broadcast or snapshot row could
    // ever place it, and the pose stream would fault on it every tick.
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!ue_wrap::engine::TryGetActorLocation(obj, loc) || !ue_wrap::engine::TryGetActorRotation(obj, rot)) {
        UE_LOGW("npc-sync[%s]: '%ls' actor %p not enrolled -- its location or rotation could not be read",
                logTag, clsName.c_str(), obj);
        return coop::element::kInvalidId;
    }
    if (outLoc) *outLoc = loc;
    auto npc = std::make_unique<coop::element::Npc>();
    std::string typeName8;
    for (size_t k = 0; k < clsName.size() && k < 63; ++k)
        typeName8.push_back(static_cast<char>(clsName[k]));
    npc->SetTypeName(std::move(typeName8));
    // The allocation takes the Registry mutex then the type mutex, the host-authoritative order;
    // the reverse-map insert is a leaf taken separately after, never nested.
    const coop::element::ElementId eid =
        NpcMirrors().AllocAndInstall(std::move(npc), /*isHost=*/true);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("npc-sync[%s]: AllocAndInstall kInvalidId for '%ls' (Registry full?) -- skipping",
                logTag, clsName.c_str());
        return coop::element::kInvalidId;
    }
    // Bind through a null-checked lookup: if the freshly allocated Element is not retrievable,
    // drain it back out and leave no reverse-map entry pointing at an unbound Element, which the
    // pose stream and the connect broadcast would iterate forever.
    coop::element::Npc* el = NpcMirrors().Get(eid);
    if (!el) {
        UE_LOGW("npc-sync[%s]: eid=%u not retrievable after AllocAndInstall -- draining (no bind)",
                logTag, eid);
        coop::element::ElementDeleter::Get().Enqueue(NpcMirrors().Take(eid));
        return coop::element::kInvalidId;
    }
    el->SetActor(obj, R::SlotOf(obj));
    if (coop::npc_mirror_brain::MeshTurns(R::ClassOf(obj))) el->MarkMeshTurns();
    coop::npc_sync::MapActorToNpcId(obj, eid);
    // A kerfur NPC also gets a stable host-range kerfur id reserved in the kerfur entity table;
    // host authority, idempotent per actor.
    if (clsName.find(L"kerfurOmega") != std::wstring::npos) {
        coop::kerfur_entity::AllocKerfurId(obj, eid, coop::kerfur_entity::Form::Npc, clsName);
    }
    // Make the registration visible now: broadcast the spawn for the newly registered NPC to the
    // peers already connected. A joiner (skipSlot) gets it in its connect broadcast, which sends
    // every tracked NPC: MTA's join, the joiner announced to the joined players with it skipped,
    // then the others' elements to the joiner alone
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1426, :1459).
    // Nothing is sent, and nothing logged, when no other peer is world-ready: the sender asks the
    // fan-out's own gate first, where MTA filters inside its fan-out (CPlayerManager.cpp:162-170).
    // MTA registers an element at its creation (reference/mtasa-blue/Server/mods/deathmatch/logic/CElement.cpp:39);
    // every creature born here or loaded with the level is enrolled by this body.
    bool spawnSent = false;
    if (s->connected() && s->AnyWorldReadyPeer(skipSlot)) {
        coop::net::EntitySpawnPayload p{};
        const std::string& tn = el->GetTypeName();
        p.className.len = 0;
        for (size_t k = 0; k < tn.size() && k < 63; ++k)
            p.className.data[p.className.len++] = tn[k];
        p.elementId = static_cast<uint32_t>(eid);
        const auto scl = ue_wrap::engine::GetActorScale3D(obj);  // mirror at true size
        p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
        p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
        p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
        p.savePersisted = savePersisted ? 1 : 0;
        p.hostHidden = coop::creature_show_looks::HiddenOnHost(obj) ? 1 : 0;
        // Carry the off-to-active dupe retire key for a window-turned-on kerfur (see
        // npc_pose_host.cpp). Stamped for every enrolment, harmless when no off-prop mirror is bound at
        // that eid, since the eid-keyed sweep finds nothing.
        const coop::element::ElementId offEid = coop::kerfur_entity::GetOriginOffEidForEid(eid);
        p.retireOffEid = (offEid == coop::element::kInvalidId) ? 0u : static_cast<uint32_t>(offEid);
        spawnSent = s->SendEntitySpawn(p, skipSlot);
        if (!spawnSent) {
            UE_LOGW("npc-sync[%s]: SendEntitySpawn failed for newly-registered eid=%u",
                    logTag, p.elementId);
        }
    }
    // A lane that says more of a creature sends nothing before its spawn. When no peer was world-ready nothing was
    // sent, and the join's snapshot carries the spawn instead.
    coop::npc_sync::NotifyHostNpcSpawnSent(static_cast<uint32_t>(eid), obj, el->GetTypeName().data(),
                                           el->GetTypeName().size(), spawnSent, -1);
    return eid;
}

// Two drills' red arms leave one creature class out of the enrolment: [dev] octa_red=no_source the Geom Octa,
// [dev] prop_act_ariral_off the Arir Slapper. A third, [dev] births_red=host, leaves out every shared birth of a
// drill step's body. A fourth, [dev] erie_birth_unlisted, the living Erie, and [dev] firetank_drill=join a Firetank.
bool LeftOutByRed(void* cls) {
    if (coop::dev::births_red::HostLeavesOut()) return true;
    static const bool s_noOcta = coop::config::ResolveEnum(::coop::config_registry::rows::octa_red) == "no_source";
    static const bool s_noAriral = coop::config::ResolveFlag(::coop::config_registry::rows::prop_act_ariral_off);
    static const bool s_noErie = coop::config::ResolveFlag(::coop::config_registry::rows::erie_birth_unlisted);
    static const bool s_noTank = coop::config::ResolveEnum(::coop::config_registry::rows::firetank_drill) == "join";
    const R::FName& name = R::NameOf(cls);
    return (s_noTank && R::NameEquals(name, L"firetank_C")) || (s_noErie && R::NameEquals(name, L"eriePlushLive_C")) ||
           (s_noOcta && R::NameEquals(name, P::name::NpcClass_GeomOcta)) ||
           (s_noAriral && R::NameEquals(name, L"arirSlapper_C"));
}

// Queue entries carry the internal index captured at catch time, so the drain validates with
// the index-paired liveness check; a raw pointer cached across a tick boundary is the recycle
// hazard. Cleared on disconnect.
struct PendingExSpawn { void* actor; R::SlotId internalIdx; };
std::mutex g_pendingMx;
std::vector<PendingExSpawn> g_pendingExSpawns;        // queued actors awaiting the GT drain
constexpr size_t kMaxPendingExSpawns = 1024;          // sanity cap (a goose plush bears 100)

// The creatures the host's game made for the host alone, under g_pendingMx: the catch leaves such a birth unqueued, and
// without this note the walk at a join would find the actor standing and share it. One born before the session, or
// loaded from a save, has no note and is shared.
std::vector<ue_wrap::CachedObjRef> g_ownBirths;

void NoteOwnBirth(void* born) {
    ue_wrap::CachedObjRef ref;
    ref.Set(born);
    std::lock_guard<std::mutex> lk(g_pendingMx);
    // The noted creatures that are gone go with each new one: their slot no longer holds them.
    std::erase_if(g_ownBirths, [](const ue_wrap::CachedObjRef& r) { return !r.Is(r.Raw()); });
    g_ownBirths.push_back(ref);
}

bool IsOwnBirth(void* actor) {
    std::lock_guard<std::mutex> lk(g_pendingMx);
    return std::any_of(g_ownBirths.begin(), g_ownBirths.end(),
                       [actor](const ue_wrap::CachedObjRef& r) { return r.Is(actor); });
}

// Queues a caught spawn for the next pump's drain.
void Queue(void* spawned) {
    const R::SlotId idx = R::SlotOf(spawned);
    std::lock_guard<std::mutex> lk(g_pendingMx);
    if (g_pendingExSpawns.size() >= kMaxPendingExSpawns) {
        // The cap exists so a stalled drain cannot grow the queue unbounded; a full queue then
        // drops every later catch quietly. Said once: the drop is per-catch, the evidence once.
        static bool s_overflowSaid = false;
        if (!s_overflowSaid) {
            s_overflowSaid = true;
            UE_LOGW("npc-sync[births]: pending queue FULL at %zu -- dropping catches until the "
                    "drain runs (a full queue mirrors nothing more this burst)",
                    g_pendingExSpawns.size());
        }
        return;
    }
    g_pendingExSpawns.push_back({spawned, idx});
}

// The Func-thunk post-native callback: fires for every deferred-spawn dispatch, visible or
// EX_CallMath, deep inside the engine spawn, so it stays cheap. The session, role and lifecycle
// gates first, so a client exits in nanoseconds for every ambient spawn in the game; then the
// shared-birth test (integers). It fires before the finish, so it only queues; the drain reads the
// real transform next pump tick.
// Hosting-gated, not connected-gated: an event that fires while the host is alone (the pyramid
// walking before the first client joins) must still enrol its actors, since identity and tracking
// are connection-independent and only the send is peer-dependent, with the join snapshot replaying
// tracked state. A connected gate here would drop them, and the joiner would see an empty world
// mid-event.
void OnBeginDeferredExSpawn(void* /*context*/, void* srcObj, void* spawned) {
    if (!spawned) return;
    auto* s = coop::npc_sync::GetSession();
    // A stopped session keeps its role, and nothing drains the queue without a running one.
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    // A creature lane whose lifecycle is disabled still catches the world actors: its own gate is in the drain.
    if (!coop::npc_sync::IsInstalled()) return;
    void* cls = R::ClassOf(spawned);
    if (!cls) return;
    if (!coop::shared_births::IsShared(cls)) {
        coop::dev::rng_roll_census::NotePassThrough(cls, /*isHostRole=*/true);
        return;
    }
    // Every shared birth, but the ones each player's game makes for itself: those are noted for the walk.
    const auto own = coop::shared_births::OwnOf(srcObj, cls, ue_wrap::ufunction_hook::CurrentCallerFrame());
    if (own == coop::shared_births::Own::EachPlayers) {
        if (coop::creature_class::IsCreature(cls)) NoteOwnBirth(spawned);
        return;
    }
    if (LeftOutByRed(cls)) return;
    // A shared slapper's player is known here, at its birth: whose thing was taken, or whose act the host runs.
    if (R::NameEquals(R::NameOf(cls), L"arirSlapper_C")) coop::slapper_target::OnBorn(spawned, srcObj);
    Queue(spawned);
}

}  // namespace

void InstallExSpawnCatch() {
    // Idempotent per UFunction and callback inside the hook install; it chains after any other
    // Func thunk on the same UFunction (the trash collect's re-pile patch), and both fire.
    if (ue_wrap::ufunction_hook::InstallPostHook(ue_wrap::facts::Resolve(kRowBeginDeferredSpawn),
                                                 &OnBeginDeferredExSpawn)) {
        UE_LOGI("npc-sync[births]: live -- every creature and listed world actor born in the host's game is enrolled "
                "at the next pump");
    } else {
        UE_LOGW("npc-sync[births]: InstallPostHook FAILED -- a creature born this session is not mirrored until "
                "a guest's join finds it, and a world actor not at all");
    }
}

void DrainPendingExSpawns() {
    auto* s = coop::npc_sync::GetSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    std::vector<PendingExSpawn> pending;
    {
        std::lock_guard<std::mutex> lk(g_pendingMx);
        if (g_pendingExSpawns.empty()) return;
        pending.swap(g_pendingExSpawns);
    }
    for (const PendingExSpawn& e : pending) {
        void* obj = e.actor;
        // Index-paired liveness: the catch-time internal index makes a recycled slot read dead
        // instead of validating a different object at the same address.
        if (!obj || !R::IsLiveAt(obj, e.internalIdx)) continue;  // died before Finish / recycled
        void* cls = R::ClassOf(obj);
        if (!cls) continue;
        // A visited map's birth is the visitor's alone. The actor is asked, placed by now.
        if (coop::level_visit::InVisitedMap(obj)) continue;
        if (!coop::creature_class::IsCreature(cls)) {
            // A world actor: the world-actor lane's own enrol, which re-gates on its list and lifecycle, dedups through
            // its reverse map and broadcasts.
            coop::world_actor_sync::HostEnroll(obj);
            continue;
        }
        // The NPC-specific lifecycle gate: without a working destroy observer an NPC Element would
        // leak, so the enrol is skipped, not the world-actor branch above.
        if (coop::npc_sync::IsHostNpcSyncDisabled()) continue;
        // Already tracked: a kerfur the conversion registered at its verb's return.
        if (coop::npc_sync::GetNpcIdForActor(obj) != coop::element::kInvalidId) continue;
        const std::wstring clsName = R::ToString(R::NameOf(cls));
        // Not save-persisted: a birth in play happens after any join's load, so no peer has a local
        // twin.
        ue_wrap::FVector loc{};
        const coop::element::ElementId eid =
            EnrollUntrackedNpcActor(obj, clsName, /*savePersisted=*/false, "births", /*skipSlot=*/-1, &loc);
        if (eid != coop::element::kInvalidId) {
            UE_LOGI("npc-sync[births]: enrolled '%ls' eid=%u at (%.0f, %.0f, %.0f)",
                    clsName.c_str(), eid, loc.X, loc.Y, loc.Z);
        }
    }
}

size_t PendingExSpawnCount() {
    std::lock_guard<std::mutex> lk(g_pendingMx);
    return g_pendingExSpawns.size();
}

bool BirthWaits(void* actor) {
    std::lock_guard<std::mutex> lk(g_pendingMx);
    for (const PendingExSpawn& e : g_pendingExSpawns)
        if (e.actor == actor) return R::IsLiveAt(actor, e.internalIdx);
    return false;
}

void ClearPendingExSpawns() {
    // The disconnect edge: entries queued in the disconnecting tick must never survive into the
    // next session, since a stale address could recycle into an unrelated live actor and pass
    // the liveness gate. Called from the npc_sync disconnect.
    auto* s = coop::npc_sync::GetSession();
    std::lock_guard<std::mutex> lk(g_pendingMx);
    g_pendingExSpawns.clear();
    // A host whose last guest left runs on, and the next one to join must not be handed the host's own creatures, so
    // the notes go with the session alone.
    if (!s || !s->running()) g_ownBirths.clear();
}

int RegisterExistingWorldNpcs(int joiningSlot) {
    // Host only: register the pre-existing and level-load NPC actors so the connect snapshot
    // mirrors them. See the header. The same end state as a caught birth's, for an actor that
    // loaded with the level.
    auto* s = coop::npc_sync::GetSession();
    if (!s || s->role() != coop::net::Role::Host) return 0;
    // Only when the host NPC lifecycle is fully armed: the destroy observer installed and the
    // lifecycle not disabled (set when the observer table is full). Allocating an NPC Element
    // without a guaranteed destroy observer would leak it and drain the host-id free stack.
    if (!coop::npc_sync::IsInstalled() || coop::npc_sync::IsHostNpcSyncDisabled()) return 0;

    // [dev] join_walk_red=nowisp: the walk leaves an untracked plain wisp out, the drill's red.
    static const bool s_redNoWisp = coop::config::ResolveEnum(::coop::config_registry::rows::join_walk_red) == "nowisp";
    // [dev] follower_red=slapper: the walk ignores the notes and shares a creature born for the host alone.
    static const bool s_redSlapper =
        coop::config::ResolveEnum(::coop::config_registry::rows::follower_red) == "slapper";
    // [dev] erie_walk_off: the Erie drill's saved red, the walk leaves the living Eries out.
    static const bool s_redNoErie = coop::config::ResolveFlag(::coop::config_registry::rows::erie_walk_off);

    int registered = 0, found = 0, alreadyTracked = 0;
    for (void* obj : ue_wrap::object_index::InstancesWhere(
             [](void* cls, void*) { return coop::creature_class::IsCreature(cls); })) {
        // The liveness guard before the string allocations; also required before the index read
        // touches the object's memory.
        if (!R::IsLive(obj)) continue;
        ++found;
        // Skip actors already tracked (enrolled by the drain or the kerfur conversion this session,
        // or a prior connect re-scan). The reverse map is the constant-time gate; without it every
        // NPC would be double-registered.
        if (coop::npc_sync::GetNpcIdForActor(obj) != coop::element::kInvalidId) { ++alreadyTracked; continue; }
        // A visited map's creature is the visitor's alone, and a creature born for the host is the host's alone.
        if (coop::level_visit::InVisitedMap(obj) || (!s_redSlapper && IsOwnBirth(obj))) continue;
        const std::wstring clsName = R::ClassNameOf(obj);
        if (s_redNoWisp && clsName == P::name::NpcClass_Wisp) continue;
        if (s_redNoErie && clsName.rfind(L"eriePlushLive", 0) == 0) continue;
        const coop::element::ElementId eid = EnrollUntrackedNpcActor(
            obj, clsName,
            // A save-keyed creature is one the joiner may have loaded itself, so its spawn (the
            // connect broadcast's, which builds the same flag) lets the joiner adopt its twin.
            ue_wrap::kerfur::HasSaveKey(obj),
            "world-enum", joiningSlot);
        if (eid == coop::element::kInvalidId) continue;
        ++registered;
    }
    if (found > 0)
        UE_LOGI("npc-sync[world-enum]: registered %d pre-existing world NPC(s) "
                "(%d allowlisted instance(s) in world, %d already tracked)",
                registered, found, alreadyTracked);
    return registered;
}

}  // namespace coop::npc_world_enum
