// coop/creatures/owner_entity_sync.h -- the OWNER-ENTITY mirror lane: each peer has its own, and
// every other peer can see it.
//
// Some entities are designed to stalk THE player. Suppressing them on clients would delete the
// encounter; host-rolling them would anchor them to the wrong player. So each peer KEEPS its native
// roll -- the spawner ticker runs on every peer -- OWNS the entity it rolled, whose native AI targets
// its own player, and BROADCASTS it so every other peer renders a display mirror.
//
// The first member is eyer_C, from ticker_eyers: the night stalker that watches you, angers when
// stared at and dashes to kill. Its roll is world-anchored, but its behaviour loop reads the LOCAL
// player, so per-peer ownership is the only shape that preserves the encounter for everyone.
//
// Identity is (transport senderPeerSlot, owner-local seq). The lane is deliberately NOT the
// host-authoritative element registry: peer-owned identity is a different axis, and npc_mirror
// hard-asserts host-range eids. Wired through subsystems; dispatch in event_dispatch_entity.

#pragma once

#include "coop/session/subsystems.h"  // DisconnectEdge

#include <cstdint>

namespace coop::net {
class Session;
struct OwnerEntitySpawnPayload;
struct OwnerEntityPosePayload;
struct OwnerEntityDestroyPayload;
}  // namespace coop::net

namespace coop::owner_entity_sync {

// Cache the session, resolve the member classes' names (the catch judges a spawn by its class's name,
// so it is hooked before a member class loads), and hook the native finish of a spawn, which every
// spawn a Blueprint or our own code makes passes: a member class born here is recorded and, with a
// peer, broadcast as OwnerEntitySpawn. ScopedMirrorSpawn keeps our own mirror spawns out of it. The
// catch is armed from its hook to a session's end. Also subscribes to the member classes' ends of play
// (coop/element/death_seam): an owned entity's end sends OwnerEntityDestroy, a mirror's drops its mark
// and row. Net-pump ensure.
void Install(coop::net::Session* session);

// 4 Hz driver (TickGameplay), the OWNER side of the lane: stream OwnerEntityPose while the entity
// moves, re-announce Spawn about every 10 s, and send again an OwnerEntityDestroy the channel
// refused. The keepalive re-announce IS the late-joiner delivery, since a receiver treats a known key
// as a pose refresh. A host alone records its entities and sends nothing, so a later joiner hears of
// them.
void Tick();

// Receivers (event_feed drain, game thread); senderPeerSlot keys the mirror. A spawn materializes
// the class at the wire transform inside a ScopedMirrorSpawn. Before its BeginPlay the copy is marked
// (coop/creatures/npc_mirror_brain), so its graph runs only what its family's row lists: it decides
// nothing here, neither anger, dash nor its own end. SetActorEnableCollision(false) keeps the
// killsphere off a viewing peer, DisableCharacterTicks stops the actor and its movement, and the
// radiation component's tick is stopped: a copy whose component does not read is destroyed. Pose
// messages drive SetActorLocation and SetActorRotation. All three kinds are client-relayable, client
// to host to other clients, and the origin never receives its own send.
void OnSpawnMsg(const coop::net::OwnerEntitySpawnPayload& p, int senderPeerSlot);
void OnPoseMsg(const coop::net::OwnerEntityPosePayload& p, int senderPeerSlot);
void OnDestroyMsg(const coop::net::OwnerEntityDestroyPayload& p, int senderPeerSlot);

// A peer left: destroy every mirror keyed to its slot (DisconnectSlot fanout).
void OnPeerLeftSlot(int slot);

// Teardown fanout. Both edges destroy ALL mirrors (they are OUR spawned actors -- they must not
// linger into SP). SessionEnd also forgets the owned entities; LastPeerLeft keeps them, they are
// this host's own and still stand.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

namespace dev {   // the drills and the fog probe read both tables
// The sequence number of this peer's own entity on `actor`, 0 when the owned list holds no row for it. Compares the
// pointer and reads nothing through it. Game thread.
uint16_t OwnedSeq(const void* actor);
// The live mirror of `ownerSlot`'s entity `seq` that stands here, or null. Game thread.
void* MirrorActor(int ownerSlot, uint16_t seq);
// How many live mirrors of other peers' entities stand here. Game thread.
int MirrorCount();
// Whether the owned list holds a row for `seq`, and whether that row waits only for a peer to take its destroy.
bool OwnedHeld(uint16_t seq);
bool OwnedPending(uint16_t seq);
// Whether a mirror row for `ownerSlot`'s `seq` stands, live actor or not.
bool MirrorHeld(int ownerSlot, uint16_t seq);
// The end drill's cleanup after a control: the owned row of `seq` goes as at its end, its destroy told. Game thread.
void DropOwnedRow(uint16_t seq);
}  // namespace dev

}  // namespace coop::owner_entity_sync
