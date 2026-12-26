// coop/items/hook_sync.h -- the grappling hook on the wire. A deployed hook is the world-side
// continuation of the `prop_hook_C` item, so it lives beside the other item lanes.
//
// THE AUTHORITY SPLIT, AND THE GAME DRAWS IT. mainPlayer_C's `activeHook` field names a hook for
// exactly as long as it belongs to the player who fired it; the game clears that field the instant
// the second end anchors, while the actor goes on standing there.
//
//   activeHook names it            -> the FIRING PEER is the syncer. Mirrors elsewhere.
//   activeHook null, actor alive   -> the HOST is the syncer. It is a save actor from then on.
//
// That is `architecture.md`'s third row word for word -- a continuously simulated element the
// interacting peer owns by assignment, whose authority returns to the host on release -- with the
// release edge handed to us by the game instead of inferred.

#pragma once

#include "coop/player/slot_mask.h"

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct HookStatePayload;
struct HookDestroyPayload;
}  // namespace coop::net

namespace coop::hook_sync {

// NEITHER HALF CAN BE THE OTHER. The reel writes through lib_C to the LOCAL player, so a host-run
// hook would reel the HOST rather than the client it belongs to; and an anchored hook must persist
// in the one save in the session, authors motion on host-owned props, and mints an item on release,
// so it cannot stay with a client.

// Install caches the session and registers the mirror brain-park: a PRE-interceptor on hook_C's
// ReceiveTick that cancels the Blueprint body for any actor in this lane's mirror table. The park
// has to be a cancel rather than a tick disable -- the class can ever tick and nothing on the
// Blueprint chain serializes whether it STARTS ticking, so the tick function registers inside
// FinishSpawningActor and any disable lands after it, and one frame of that body reels THE VIEWING
// PEER'S OWN PLAYER toward someone else's hook. The gate is per-ACTOR, not per-role: every peer
// holds its own real hooks and other peers' mirrors in the same class at the same time.
//
// It also hears hook_C's end of play, subclasses included (coop/element/death_seam): an own hook's
// end sends HookDestroy, a mirror's end drops it from the tables.
// Idempotent; retries while the class has not loaded. Net-pump ensure.
void Install(coop::net::Session* session);

// IDENTITY is `(sender slot, owner-local seq)` and it is STABLE ACROSS THE HANDOFF: the anchor does
// not rename the hook, it moves who may write it. It deliberately sits outside the element
// registry, which `coop/creatures/owner_entity_sync.h` already settled for the same reason --
// peer-owned identity is a different axis. The handoff itself is `coop/items/hook_anchor`.
//
// LATE JOIN, per phase. Owner phase: the owner's keepalive re-announce, relayed by the host, which
// is `owner_entity_sync`'s own mechanism and the reason this lane needs no host replay table for
// it. Anchored phase: the host's save, plus a replay for the window a save capture missed.
//
// The driver serves the OWNER side and the host's prop claims. OWNER: read `activeHook` (one load),
// track the actor through a liveness-checked reference, send HookState on a phase change or a moved
// head, keepalive, hand an anchored hook to the host, and send again a HookDestroy no peer took. A
// hook's death, own or mirrored, comes through its end of play. Costs one pointer read while the
// local player has no hook.
void Tick();

// Receivers, game thread, `senderPeerSlot` keys the mirror.
void OnStateMsg(const coop::net::HookStatePayload& p, int senderPeerSlot);
void OnDestroyMsg(const coop::net::HookDestroyPayload& p, int senderPeerSlot);

// A peer left: drop its OWNER-PHASE mirrors. Anchored rows are deliberately kept -- the host owns
// those now, and the peer leaving has nothing to do with them.
void OnPeerLeftSlot(int slot);

// Whether this peer holds a live mirror of a hook that peer `ownerSlot` owns, in its owner phase or
// anchored. With `tied` the mirror must also carry this host's own constraint on what the owner's
// hook bit: HOST only, a client never ties a mirror. Read by the hook drag selftest, which sees the
// hook the other peer plants as this peer holds it. Game thread.
bool HasMirrorFrom(int ownerSlot, bool tied);

// The element id of what peer `ownerSlot`'s hook bit, as that hook's latest state on this peer
// named it: the host's id for a tracked prop, which a client holds as its mirror row's id too.
// Zero when this peer holds no live mirror of that peer's hook, the hook has bitten nothing, or
// what it bit is not a tracked prop. Read by the hook drag selftest, whose peer that does not
// plant takes the planter's prop from it. Game thread.
uint32_t BittenEidFrom(int ownerSlot);

// The player slots whose hook pulls `actor` (slot 0 the host): the claim pass's last reading, at most a
// 20 Hz pass old; empty for a prop no player's hook pulls (an anchored or level hook is a tether, not a hold). Host only;
// game thread.
coop::players::SlotMask PlayerHookHolders(void* actor);

// Session end: destroy every mirror. They are actors WE spawned and must not linger into
// single-player.
//
// WHERE THE FORCE IS. A hook's constraint exists on the host and nowhere else
// (coop/items/hook_constraint): a client's hook names what its head bit on its HookState and the
// host ties its mirror of that hook to its own copy of the actor, against the owner's puppet,
// while every constraint a client's game builds -- its own hook's, an anchored mirror's, a
// save-loaded hook's -- is broken at the seam that builds it. Every prop a hook on the host is
// tied to, whichever peer fired the hook, is then streamed by the driven-prop channel
// (hook_prop_claim.cpp). Two peers hooking one prop is two host constraints on one host body.
void OnDisconnect();

namespace dev {   // the end drill reads the lane's rows; all game thread
// The sequence number of this peer's own hook on `actor`, 0 when the lane owns none there. Compares the pointer only.
uint16_t OwnedSeq(const void* actor);
// Whether the own hook `seq` waits only for a peer to take its destroy.
bool OwnedPending(uint16_t seq);
size_t OwnedCount();
// The end drill's cleanup after a control: the own row of `seq` goes as at its end, its destroy told.
void DropOwnedRow(uint16_t seq);
// The live owner-phase mirror of `ownerSlot`'s hook `seq`, or null; and whether a row stands for it at all.
void* MirrorActor(int ownerSlot, uint16_t seq);
bool MirrorHeld(int ownerSlot, uint16_t seq);
// Whether the ReceiveTick park's index holds `actor`.
bool ParkHolds(const void* actor);
}  // namespace dev

}  // namespace coop::hook_sync
