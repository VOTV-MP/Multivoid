// coop/world/world_actor_connect.cpp -- the world-actor lane's connection edges, split from world_actor_sync.cpp under
// the modular file-size rule: the teardown a session end or a host's last client leaving runs (OnDisconnect), and the
// host's connect snapshot for a joiner (QueueConnectBroadcastForSlot). The state they read stays in
// world_actor_sync.cpp and is reached through world_actor_detail.h.

#include "coop/world/world_actor_sync.h"

#include "world_actor_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/wa_keep_drill.h"  // [dev] the keep drill: the host edge noted, and its red arm
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/identity_destroy.h"  // RetireMirror: the one destroy funnel
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/items/coingun_sync.h"   // the coin birth value
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/disconnect_edge.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"  // AddWorldChangeListener

#include <cstddef>
#include <string>
#include <vector>

namespace coop::world_actor_sync {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
using coop::element::WaMirrors;

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    detail::ForgetStandingWalk();  // on either edge: what stands is walked again, and an enrolled actor keeps its id
    // A host whose last client left lives on: its world actors and the destroy gate's reverse map stay,
    // and only the poses the peers were last sent go (MTA: CGame::QuitPlayer deletes the player's element
    // alone, reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1596). A client and a session that
    // ended take SessionEnd, and drain below.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) {
        std::vector<coop::element::WorldActor*> held;
        WaMirrors().Snapshot(held);
        for (coop::element::WorldActor* el : held) if (el) el->ForgetSentPose();
        UE_LOGI("world-actor: the last client left -- %zu tracked WorldActor element(s) stay with the host", held.size());
        return;
    }
    // Drain the WorldActor manager: K2_DestroyActor only the client mirror actors; the host's real
    // elements are release-only, and the real actors stay in the host world.
    std::vector<coop::element::WorldActor*> snap;
    WaMirrors().Snapshot(snap);
    void* const k2DestroyFn = detail::GetSpawnPath().k2DestroyFn;
    size_t nMirrors = 0, nHost = 0, nK2 = 0;
    for (coop::element::WorldActor* el : snap) {
        if (!el) continue;
        if (!el->IsMirror()) { ++nHost; continue; }
        ++nMirrors;
        void* actor = el->GetActor();
        // IsLiveAt, not plain IsLive: a teardown drain of a cached mirror actor followed by a
        // K2_DestroyActor call is exactly the recycled-slot shape, where a foreign live occupant
        // passes IsLive and the call runs on the wrong object. The WorldActor stores its index.
        if (actor && k2DestroyFn && el->HoldsLive(actor)) {
            R::CallFunction(actor, k2DestroyFn, nullptr);  // K2_DestroyActor (game thread)
            ++nK2;
        }
    }
    ClearMirrorActors();   // the raw-pointer mirror set must not outlive the mirrors
    const size_t total = WaMirrors().DrainAll();
    if (total > 0)
        UE_LOGI("world-actor: drained %zu WorldActor element(s) (%zu host release-only, %zu client "
                "mirror(s); K2 on %zu live mirror actor(s))", total, nHost, nMirrors, nK2);
    detail::ClearHostReverseMap();
}

namespace {

enum class Sent { Yes, Unbound, Unread, Failed };

// The spawn of one tracked element (its class and current transform) to one client.
Sent SendSpawn(coop::net::Session& s, int peerSlot, coop::element::WorldActor* el) {
    void* actor = el->GetActor();
    if (!actor || !el->HoldsLive(actor)) return Sent::Unbound;
    // A row at the origin or at a zero facing would misplace the joiner's mirror: an actor whose
    // location or rotation cannot be read is left out, named and counted.
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) {
        UE_LOGW("world-actor: connect-snapshot -- WA eid=%u left out for slot %d, its location or rotation "
                "could not be read", static_cast<unsigned>(el->GetId()), peerSlot);
        return Sent::Unread;
    }
    coop::net::WorldActorSpawnPayload p{};
    const std::string& tn = el->GetTypeName();
    p.className.len = 0;
    for (size_t i = 0; i < tn.size() && i < 63; ++i)
        p.className.data[p.className.len++] = tn[i];
    p.elementId = static_cast<uint32_t>(el->GetId());
    const auto scl = E::GetActorScale3D(actor);  // the piramid is scale 2
    p.locX = loc.X; p.locY = loc.Y; p.locZ = loc.Z;
    p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
    p.scaleX = scl.X; p.scaleY = scl.Y; p.scaleZ = scl.Z;
    detail::FillBirthBlob(p, R::ClassOf(actor), actor);
    // The late-join half of the birth instrument: without it this leg printed on the client
    // only, and a joiner's coins had no host-side value to pair against.
    if (coop::coingun_sync::IsCoinClass(R::ClassOf(actor))) {
        int32_t pts = -1;
        std::wstring mat;
        coop::coingun_sync::DescribeCoin(actor, pts, mat);
        UE_LOGI("world-actor[host snapshot]: baocoin_C eid=%u birthLen=%u points=%d mat='%ls' "
                "-> slot %d", p.elementId, p.birthLen, pts,
                mat.empty() ? L"<unresolved>" : mat.c_str(), peerSlot);
    }
    return s.SendReliableToSlot(peerSlot, coop::net::ReliableKind::WorldActorSpawn, &p, sizeof(p)) ? Sent::Yes : Sent::Failed;
}

}  // namespace

void QueueConnectBroadcastForSlot(int peerSlot) {
    // Host only: re-send the spawn (class and current transform) for every already-spawned WA to a
    // freshly connected client, so a joiner mirrors actors that spawned before it joined. The
    // client's materialise is idempotent through the mirror manager.
    auto* s = detail::Session();
    if (!s || s->role() != coop::net::Role::Host) return;
    if (peerSlot < 1) return;  // SendReliableToSlot range-validates the upper bound

    std::vector<coop::element::WorldActor*> elems;
    WaMirrors().Snapshot(elems);
    int sent = 0, unbound = 0, unread = 0;
    for (coop::element::WorldActor* el : elems) {
        if (!el) continue;
        switch (SendSpawn(*s, peerSlot, el)) {
        case Sent::Yes:     ++sent; break;
        case Sent::Unbound: ++unbound; break;
        case Sent::Unread:  ++unread; break;
        case Sent::Failed:  break;
        }
    }
    if (sent > 0 || unbound > 0 || unread > 0)
        UE_LOGI("world-actor: connect-snapshot -- sent %d existing WA(s) to slot %d (%zu element(s), "
                "%d unbound-skipped, %d unread-skipped)", sent, peerSlot, elems.size(), unbound, unread);
    coop::dev::wa_keep_drill::NoteConnectSnapshot(peerSlot, sent, elems.size());  // [dev] the keep drill's host verdict point
}

bool SendBirthToSlot(unsigned int eid, int peerSlot) {
    auto* s = detail::Session();
    if (!s || s->role() != coop::net::Role::Host || peerSlot < 1) return false;
    coop::element::WorldActor* const el = WaMirrors().Get(eid);
    return el && !el->IsMirror() && SendSpawn(*s, peerSlot, el) == Sent::Yes;
}

namespace {

// The world changed: a host's kept elements named actors of the world that left, and the reverse map keys their
// addresses, which a new actor can take. They go now, by the funnel the pose walk's dead-retire uses, with the same
// destroy to a connected peer, so no element outlives its world and no later retire erases a new actor's entry. A
// client holds no host element, so this is a no-op there.
void OnWorldChange() noexcept {
    std::vector<coop::element::WorldActor*> held;
    WaMirrors().Snapshot(held);
    auto* const s = detail::Session();
    const bool tell = s && s->connected() && s->role() == coop::net::Role::Host;
    size_t gone = 0;
    for (coop::element::WorldActor* el : held) {
        if (!el || el->IsMirror()) continue;
        const coop::element::ElementId eid = el->GetId();
        coop::element::RetireMirror(eid);
        ++gone;
        if (!tell) continue;
        coop::net::EntityDestroyPayload dp{};
        dp.elementId = static_cast<uint32_t>(eid);
        s->SendReliable(coop::net::ReliableKind::WorldActorDestroy, &dp, sizeof(dp));
    }
    detail::ClearHostReverseMap();
    if (gone > 0) UE_LOGI("world-actor: the world changed -- %zu host element(s) retired with it", gone);
}

}  // namespace

namespace detail {

// Registered once, from Install (every pump tick). The tree's holders of per-world state subscribe the same way
// (building_lifecycle's rows, dingus_sync's found set).
void ListenForWorldChange() {
    static bool s_listening = false;
    if (s_listening) return;
    s_listening = true;
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

}  // namespace detail

}  // namespace coop::world_actor_sync
