// coop/world/world_actor_sync.h -- the host-authoritative mirror of the non-character event
// actors (saucers, the mothership, the space jellyfish) that fly in on events. The
// character-only NPC mirror cannot replicate them: it drives position, yaw-only rotation and
// the character movement component. So this is a self-contained sibling of the NPC sync: its
// own world-actor element (transform only, full rotation), its own mirror manager and its own
// wire (a reliable spawn and destroy, an unreliable pose batch). Which classes it carries is one
// list (IsListed). Their births are judged with the creatures' (coop/world/shared_births): a
// guest's game is refused its own, and the host's are caught at the deferred spawn
// (coop/creatures/npc_world_enum) and enrolled at the next pump (HostEnroll). The host destroy
// observer broadcasts the destroy and releases the element; the host pose tick publishes one
// pose batch; the client receivers materialise a transform-only mirror (deferred spawn, tick
// parked) and destroy it; the client tick drives every mirror; the connect broadcast re-sends
// live spawns. What of the Erie family, the pillars, the Hole, the snowmen and the green fire stood before the session is
// enrolled by one walk, once a session, after the world settles.

#pragma once

#include "ue_wrap/core/class_resolve.h"  // Family (WorldActorFamily)
#include "coop/session/disconnect_edge.h"

namespace coop::net {
class Session;
struct WorldActorSpawnPayload;
struct EntityDestroyPayload;
}  // namespace coop::net

namespace coop::world_actor_sync {

// Resolve the deferred spawn path the mirror spawns by, and register the destroy observer.
// Idempotent with retries (the engine's classes may not be listed yet). Caches the session for
// the receivers. Called every pump tick from the subsystems install.
void Install(coop::net::Session* session);

// True once the install attempt completed (it stops retrying), as the NPC sync's.
bool IsInstalled();

// Whether the lane carries `cls`: its own name, not a parent's, is on the allowlist (ue_wrap/core/sdk_profile_names.h,
// kWorldActorAllowlist). The names are made into FNames on the first call and compared as integers. False for null. Game
// thread.
bool IsListed(void* cls);

// The family a resolver caller names for a world actor: the allowlist's class names, by the registry's tags before a
// load and by IsListed on the class.
const ue_wrap::class_resolve::Family& WorldActorFamily();

// Teardown: drain the mirrors (destroy the client ones, release-only the host ones) and clear
// the host reverse map. On LastPeerLeft (a host whose last client left)
// it keeps its tracked actors and the reverse map, and forgets only the poses the peers were sent, so a
// lone rejoiner's connect snapshot carries them. Game thread.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// Host: read each live allowlisted actor's transform each tick and publish one pose batch for
// the net thread to fan out, so client mirrors move. Also the pose walk's dead-retire seam: a
// bound actor that reads dead closes its lifecycle here (the retire plus the destroy
// broadcast), since an event-end self-destroy is invisible to the destroy observer. A no-op
// on a client or a solo peer. Game thread.
void TickPoseStream();

// Client: drain the latest pose batch into an interpolation window per actor, then advance
// and drive every live mirror. A no-op on the host. Game thread.
void TickClientWorldActors();

// Client: the drive alone, every live mirror advanced and driven (the pyramid's component writes after its Tick),
// with no batch taken. A no-op on the host. TickClientWorldActors calls it. Game thread.
void StepMirrors();

// Host: re-send the spawn (the class and the current transform) for every already-spawned
// actor to a freshly connected client, so a joiner mirrors actors that spawned before it
// joined. Game thread.
void QueueConnectBroadcastForSlot(int peerSlot);

// Host: send the connect broadcast's spawn of one tracked actor to one client again, whose copy its own game destroyed. A
// client whose copy stands drops it as a duplicate. False when the element is not the host's or was not sent. Game thread.
bool SendBirthToSlot(unsigned int eid, int peerSlot);

// Client receiver: materialise a transform-only mirror for a host spawn. Game thread (the
// event drain posts it; the UFunction calls inside are game-thread only).
void OnWorldActorSpawn(const coop::net::WorldActorSpawnPayload& payload);

// Client receiver: tear down the mirror for a host destroy. Game thread.
void OnWorldActorDestroy(const coop::net::EntityDestroyPayload& payload);

// The host's enrolment of a live listed actor: the element, the actor bind, the reverse map and the spawn broadcast. Called
// at the drain of the spawn catch, after the finish, so the transform is real, and by an owner that knows its actor. A
// second call for one actor returns the first's id. Returns the element id, or 0 if not enrolled. Game thread.
unsigned int HostEnroll(void* actor);

// The host lets go of a tracked actor: its element is retired and its destroy broadcast, so every copy ends. The destroy
// observer's own step, and an owner's whose actor lives on unseen (the Cookier after its walk, coop/world/cookier_sync).
// False when the actor was not tracked. Game thread.
bool HostRelease(void* actor);

namespace dev {   // called only from src/coop/dev/
void WalkStandingAgain();  // HOST: what stands is walked once more at the next tick. Game thread.
bool StandingWalked();     // HOST: this session's walk over what stood has run. Game thread.
}  // namespace dev

// [dev] A drill's hold on the enrolment of one class: while held, HostEnroll takes no actor of it. Null ends it. The
// string is the caller's and must outlive the hold. Game thread.
void DevHoldEnrol(const wchar_t* className);

// Who is a mirror, and when one is being born. Added for the coin-gun sync, which must decide,
// inside a component-overlap delegate, whether the coin it is looking at is a host-owned
// mirror (suppress: a client never credits) or genuine local content (leave native: two
// cooked maps carry placed coins, and cancelling those would make them permanently
// uncollectable and ghosted). Two calls because one is not enough: a mirror's
// component-bound delegates bind during begin-play, inside the finish spawn, before the
// mirror row is installed, so a row lookup alone loses the race for anything seeded onto a
// peer standing where the actor lands. Consumers test both.

// True if `actor` is a live wire-materialised mirror on this peer. Constant time. Any thread.
bool IsMirroredActor(void* actor);

// Register or unregister a materialised mirror. Called by the mirror path only. Any thread.
void NoteMirrorActor(void* actor, bool add);

// Drop every entry. Called from the teardown drain, so no mirror's entry outlives it. Any thread.
void ClearMirrorActors();

// The element id of the mirror this thread is materialising right now, or 0 outside the
// window. Knowing the window is open is not enough for a consumer that must name the actor
// being born: the collect lane suppressed a pickup on mirror-or-materialising and then
// forwarded on mirror alone, so a coin collected inside its own materialisation was cancelled
// and never forwarded, and neither peer credited it; the window carries the identity the
// mirror path already has. A fallback, never the first answer: the window belongs to the
// actor being spawned, and registering its collision can fire delegates on other,
// already-mirrored actors it lands on, so ask the actor for its own eid first and reach for
// this only when it has none and the window is open.
unsigned int MaterializingEid();

// The actor this thread is materialising, or null before the deferred begin has produced it
// (and outside the window). Published between the deferred begin and the finish, exactly
// the gap the actor exists in but its mirror row does not. An is-this-a-mirror test compares
// its actor against this one.
void* MaterializingActor();

// Publish the actor into the open window. Called by the mirror path only, once, after the
// deferred begin returns and before the finish. A no-op outside a window.
void NoteMaterializingActor(void* actor);

// The RAII publisher for that window. Constructed by the mirror path around its spawn pair,
// with the eid it is about to install.
struct MaterializeScope {
    explicit MaterializeScope(unsigned int eid);
    ~MaterializeScope();
    MaterializeScope(const MaterializeScope&) = delete;
    MaterializeScope& operator=(const MaterializeScope&) = delete;

private:
    unsigned int prevEid_   = 0;
    void*        prevActor_ = nullptr;
};

}  // namespace coop::world_actor_sync
