// coop/creatures/npc_sync.cpp -- the host side of NPC sync: the reverse map, the two ways a creature's
// end reaches EntityDestroy (the K2_DestroyActor PRE, and the engine's end of play for a destroy the PRE
// cannot see), and the silent register and release the kerfur conversion uses. Creatures are enrolled by
// npc_world_enum.cpp (the spawn catch and the level walk); the receivers live in npc_mirror.cpp, the pose
// egress in npc_pose_host.cpp, the install in npc_sync_install.cpp, a guest's refusal of its own births in
// shared_births.cpp.

#include "coop/creatures/npc_sync.h"
#include "npc_sync_internal.h"  // the callbacks the install registers (impl-private, src-local)
#include "npc_mirror_families.h"  // MeshTurns: the word an element keeps from its bind

#include "coop/dev/end_red.h"   // [dev] end_drill's mute of the end handler
#include "coop/element/element_deleter.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/identity_destroy.h"   // RetireMirror, the single destroy funnel
#include "coop/element/npc.h"
#include "coop/creatures/creature_class.h"  // IsCreature, the family's test
#include "coop/creatures/kerfur_entity.h"   // ReleaseKerfurForEid: a dead kerfur's id is released
#include "coop/net/session.h"
#include "coop/creatures/npc_mirror.h"
#include "coop/creatures/npc_world_enum.h"  // ClearPendingExSpawns at disconnect
#include "coop/world/creature_event_relay.h"  // OnNpcEnrolled: a creature enrolled after its own setEvent(true)
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::npc_sync {
namespace {

namespace R = ue_wrap::reflection;

// The session pointer the destroy observer reads role() and Send*() through; an atomic, since the
// harness may SetSession(nullptr) at shutdown.
std::atomic<coop::net::Session*> g_session_ptr{nullptr};

inline coop::net::Session* LoadSession() {
    return g_session_ptr.load(std::memory_order_acquire);
}

// Every Npc Element, host-allocated or client-mirrored, is owned by the one MirrorManager<Npc>
// (NpcMirrors()). A process is host or client, so the manager holds either kind, never both, and
// IsMirror() is the discriminator the drain uses.
using coop::element::NpcMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// The reverse map, live actor to ElementId, filled at enrolment; the K2_DestroyActor PRE's O(1)
// lookup is the gate for "an NPC we own". Host bookkeeping, not identity, so not the manager's.
// Guarded by a leaf lock: the destroy paths release it before NpcMirrors().Take or an Npc destructor,
// and AllocAndInstall never touches it.
// Each entry holds the actor's SlotId at the enrolment: a creature born at a dead one's address is not already tracked.
std::mutex g_actorToNpcIdMutex;
struct NpcRef {
    coop::element::ElementId eid;
    R::SlotId slot;
};
std::unordered_map<void*, NpcRef> g_actorToNpcId;

// The listeners told of a host NPC retire. Each slot is an atomic written once by compare-exchange and read with
// acquire; no count exists to race.
using RetireFn = void (*)(uint32_t);
constexpr int kMaxRetireListeners = 2;
std::atomic<RetireFn> g_retireListeners[kMaxRetireListeners] = {};

// The listeners told of a spawn's send. Game thread, so plain slots.
constexpr int kMaxSpawnSentListeners = 2;
SpawnSentFn g_spawnSentListeners[kMaxSpawnSentListeners] = {};

void NotifyHostNpcRetired(coop::element::ElementId eid) {
    for (std::atomic<RetireFn>& slot : g_retireListeners) {
        const RetireFn fn = slot.load(std::memory_order_acquire);
        if (!fn) return;
        fn(static_cast<uint32_t>(eid));
    }
}

}  // namespace; the callbacks below are named, registered by npc_sync_install.cpp

// The K2_DestroyActor PRE, fired for every actor destroy: the reverse-map lookup is the gate (a
// non-NPC touches the lock and returns); a hit Takes the Element from the manager, defers its
// destruction to the game-thread flush and broadcasts EntityDestroy.
void NpcDestroy_PRE(void* self, void* /*function*/, void* /*params*/) {
    if (!self) return;
    coop::element::ElementId eid = coop::element::kInvalidId;
    {
        std::lock_guard<std::mutex> lk(g_actorToNpcIdMutex);
        auto it = g_actorToNpcId.find(self);
        if (it == g_actorToNpcId.end()) return;  // not an NPC we track
        const bool own = R::IsSlotStill(self, it->second.slot);   // else a dead creature's entry at this address
        eid = it->second.eid;
        g_actorToNpcId.erase(it);
        if (!own) return;
    }
    // Drain the Element and defer its destruction to the game-thread flush; the leaf lock is
    // released above, so Take's mutex and the deferred FreeId's never nest with it. Take returns
    // null on an already drained eid (a double destroy, or a disconnect race).
    coop::element::RetireMirror(eid);
    NotifyHostNpcRetired(eid);
    // A kerfur reaching this seam died for good: a conversion destroys its old form from inside
    // the blueprint, where the PRE cannot see it, and the converge at the verb's return releases
    // that form itself. A no-op for any other NPC.
    coop::kerfur_entity::ReleaseKerfurForEid(eid);
    UE_LOGI("npc-sync[host destroy PRE]: actor=%p Npc eid=%u released (deferred)", self, eid);
    // Broadcast EntityDestroy so the client mirrors tear their copy down.
    auto* s = LoadSession();
    if (!s || !s->connected()) return;
    if (s->role() != coop::net::Role::Host) return;
    if (!s->SendEntityDestroy(static_cast<uint32_t>(eid))) {
        UE_LOGW("npc-sync[host destroy PRE]: SendEntityDestroy failed for eid=%u", eid);
    }
}

// A creature's end of play, handed out by the death seam's drain: the destroys the PRE cannot see (a
// wisp's self-despawn is a call from inside its own Blueprint), a stream-out, a lifespan. An element
// the PRE or a conversion already took is not retired again: SyncDestroyedNpcByEid run twice would send
// EntityDestroy twice.
void OnNpcEnd(const coop::element::death_seam::Death& death) {
    UE_ASSERT_GAME_THREAD("npc_sync::OnNpcEnd");
    namespace ER = coop::dev::end_red;
    if (ER::Armed() && ER::Is(ER::Red::Npc, death.actor)) return;   // [dev] end_drill's control
    if (death.mirror) return;
    auto* s = LoadSession();
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    coop::element::Npc* el = NpcMirrors().Get(death.eid);
    const bool untested = ER::Armed() && ER::Is(ER::Red::NpcStillOurs, death.actor);   // [dev] the test below off
    if (!untested && (!el || !el->Names(death.actor, death.slot))) return;
    SyncDestroyedNpcByEid(death.eid, death.actor);
}

void SetSession(coop::net::Session* session) {
    g_session_ptr.store(session, std::memory_order_release);
}

void OnDisconnect() {
    // One drain for both roles: npc_mirror::DrainClientMirrors empties the manager, destroying only
    // the IsMirror() elements (client mirrors) and releasing the host's real Elements (their actors
    // stay in the world); then the reverse map is cleared. K2_DestroyActor inside the drain is game
    // thread only; the caller is on it.
    coop::npc_mirror::DrainClientMirrors();
    {
        std::lock_guard<std::mutex> lk(g_actorToNpcIdMutex);
        g_actorToNpcId.clear();
    }

    // Drop queued, undrained spawn catches: a stale address must never drain into the next session.
    coop::npc_world_enum::ClearPendingExSpawns();
}

// The accessors npc_mirror reads through, each wrapping one internal global, so there is no
// second copy.

coop::net::Session* GetSession() {
    return g_session_ptr.load(std::memory_order_acquire);
}

const ue_wrap::class_resolve::Family& NpcFamily() {
    static const ue_wrap::class_resolve::Family family{L"NPC", ue_wrap::profile::name::kNpcAllowlist,
                                                       ue_wrap::profile::name::kNpcAllowlistSize,
                                                       &coop::creature_class::IsCreature};
    return family;
}

coop::element::ElementId GetNpcIdForActor(void* actor) {
    if (!actor) return coop::element::kInvalidId;
    std::lock_guard<std::mutex> lk(g_actorToNpcIdMutex);
    auto it = g_actorToNpcId.find(actor);
    if (it == g_actorToNpcId.end()) return coop::element::kInvalidId;
    if (R::IsSlotStill(actor, it->second.slot)) return it->second.eid;
    g_actorToNpcId.erase(it);
    return coop::element::kInvalidId;
}

void SyncDestroyedNpcByEid(coop::element::ElementId eid, void* actorKey) {
    // The retire of a creature whose element is named: its actor's end of play, or a conversion that
    // made no successor. Keyed by eid: a same-address rebind may have
    // overwritten the reverse map, and keying by eid can never retire a different NPC; the map entry
    // goes only if it still maps to this eid. `actorKey` is never dereferenced.
    if (eid == coop::element::kInvalidId) return;
    if (actorKey) {
        std::lock_guard<std::mutex> lk(g_actorToNpcIdMutex);
        auto it = g_actorToNpcId.find(actorKey);
        if (it != g_actorToNpcId.end() && it->second.eid == eid) g_actorToNpcId.erase(it);
    }
    coop::element::RetireMirror(eid);  // Take + deferred ~Npc/FreeId; no-op if already drained
    NotifyHostNpcRetired(eid);
    // A kerfur dead outside a conversion, as at the destroy PRE; a no-op for any other NPC.
    coop::kerfur_entity::ReleaseKerfurForEid(eid);
    UE_LOGI("npc-sync[retire by eid]: Npc eid=%u actor=%p released",
            static_cast<uint32_t>(eid), actorKey);
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    if (!s->SendEntityDestroy(static_cast<uint32_t>(eid))) {
        UE_LOGW("npc-sync[retire by eid]: SendEntityDestroy failed for eid=%u", eid);
    }
}

bool OnHostNpcRetired(void (*fn)(uint32_t eid)) {
    if (!fn) return false;
    for (std::atomic<RetireFn>& slot : g_retireListeners) {
        RetireFn expected = nullptr;
        if (slot.compare_exchange_strong(expected, fn, std::memory_order_acq_rel)) return true;
        if (expected == fn) return true;
    }
    static std::atomic<bool> sSaid{false};
    if (!sSaid.exchange(true))
        UE_LOGW("npc-sync: the host retire listener list is full (%d) -- a listener was refused (said once)",
                kMaxRetireListeners);
    return false;
}

bool OnHostNpcSpawnSent(SpawnSentFn fn) {
    UE_ASSERT_GAME_THREAD("npc_sync::OnHostNpcSpawnSent");
    if (!fn) return false;
    for (SpawnSentFn& slot : g_spawnSentListeners) {
        if (!slot) slot = fn;
        if (slot == fn) return true;
    }
    static bool s_said = false;
    if (!s_said) {
        s_said = true;
        UE_LOGW("npc-sync: the spawn-sent listener list is full (%d) -- a listener was refused (said once)",
                kMaxSpawnSentListeners);
    }
    return false;
}

void NotifyHostNpcSpawnSent(uint32_t eid, void* actor, const char* className, size_t classLen, bool sent, int slot) {
    for (const SpawnSentFn fn : g_spawnSentListeners) {
        if (!fn) return;
        fn(eid, actor, className, classLen, sent, slot);
    }
}

coop::element::ElementId RegisterHostNpcSilent(void* actor, const std::wstring& className) {
    // An enrolment (an Npc Element, the bound actor, the reverse-map entry) for the turn-on kerfur
    // at its verb's return, ahead of the drain, without the EntitySpawn: the conversion's sole
    // signal is KerfurConvert. Game thread.
    if (!actor) return coop::element::kInvalidId;
    auto npc = std::make_unique<coop::element::Npc>();
    std::string typeName8;
    for (size_t i = 0; i < className.size() && i < 63; ++i)
        typeName8.push_back(static_cast<char>(className[i]));
    npc->SetTypeName(std::move(typeName8));
    const coop::element::ElementId eid =
        NpcMirrors().AllocAndInstall(std::move(npc), /*isHost=*/true);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("npc-sync[silent register]: AllocAndInstall kInvalidId for '%ls' (Registry full?)",
                className.c_str());
        return coop::element::kInvalidId;
    }
    coop::element::Npc* el = NpcMirrors().Get(eid);
    if (!el) {
        coop::element::RetireMirror(eid);
        UE_LOGW("npc-sync[silent register]: eid=%u not retrievable after AllocAndInstall -- drained",
                static_cast<uint32_t>(eid));
        return coop::element::kInvalidId;
    }
    el->SetActor(actor, R::SlotOf(actor));
    if (coop::npc_mirror_brain::MeshTurns(R::ClassOf(actor))) el->MarkMeshTurns();
    MapActorToNpcId(actor, eid);
    UE_LOGI("npc-sync[silent register]: host NPC %p class '%ls' -> eid=%u (no EntitySpawn broadcast)",
            actor, className.c_str(), static_cast<uint32_t>(eid));
    return eid;
}

void ReleaseNpcElementSilent(coop::element::ElementId eid) {
    // NpcDestroy_PRE's teardown without the EntityDestroy: the kerfur converge releases the dying
    // form this way, and KerfurConvert carries oldEid so the clients tear their mirror down. Game
    // thread.
    if (eid == coop::element::kInvalidId) return;
    std::unique_ptr<coop::element::Npc> drained = NpcMirrors().Take(eid);
    if (drained) {
        if (void* actor = drained->GetActor()) {
            std::lock_guard<std::mutex> lk(g_actorToNpcIdMutex);
            auto it = g_actorToNpcId.find(actor);   // the address may hold a newer creature's entry by now
            if (it != g_actorToNpcId.end() && it->second.eid == eid) g_actorToNpcId.erase(it);
        }
    }
    // Defer the destruction to the game-thread flush; a null drained (already released) makes
    // Enqueue a no-op.
    coop::element::ElementDeleter::Get().Enqueue(std::move(drained));
    NotifyHostNpcRetired(eid);
    // A silent release is safe only if a KerfurConvert carrying this eid as oldEid follows; without
    // one the client's mirror orphans invisibly. Each caller binds the new form right after it, and a
    // converge that cannot bind retires the NPC as a plain death (SyncDestroyedNpcByEid) instead.
    UE_LOGI("npc-sync[silent release]: Npc eid=%u released (no EntityDestroy broadcast -- MUST be paired "
            "with a KerfurConvert or the client mirror orphans)", static_cast<uint32_t>(eid));
}

void MapActorToNpcId(void* actor, coop::element::ElementId eid) {
    // Insert or overwrite the reverse-map entry, published once an enrolment has bound its Element.
    // The leaf lock never nests under the Registry or type mutex.
    if (!actor) return;
    const R::SlotId slot = R::SlotOf(actor);
    {
        std::lock_guard<std::mutex> lk(g_actorToNpcIdMutex);
        g_actorToNpcId[actor] = {eid, slot};
    }
    // Both callers enrol a creature after its BeginPlay ran, so its own setEvent(true) was not counted by the
    // relay's watch; the lock is released first, since the relay reads the registry.
    coop::creature_event_relay::OnNpcEnrolled(eid, actor);
}

}  // namespace coop::npc_sync
