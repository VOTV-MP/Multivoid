// coop/player/puppet_seat.h -- the one owner of a remote player's body sitting in a seat of an ATV, the driver's or a
// passenger's, or on a chair.
//
// The seat table (coop/interactables/atv_seat_table) says which ATV a peer sits on; this owner keeps that as a target per
// peer slot and acts on it at the events that can change the answer: the seat change, the body's birth, a ragdoll rise or stop.
// With a live ATV and a body it attaches the body to the ATV once (K2_AttachToActor, KeepWorld), so the engine carries the
// body with the ATV and nothing writes it per frame, sets the AnimBP's seat pose (`isOnAtv`) and turns collision off. When
// the target goes it detaches, restores the pose and collision, and tells the RemotePlayer to re-base its yaw.
// The target lives here, not on the RemotePlayer, so a seat stored before the peer's first pose is applied by the birth call.
// Every entry point returns at once for a slot at or past kMaxPeers. Game thread.

#pragma once

#include "ue_wrap/core/slot_id.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::puppet_seat {

// Resolves seat `seatIndex` of the ATV filed under `key`: the live ATV, its SlotId and the seat's world transform.
// False when there is no live ATV or no seat transform (atv_seat_table::ResolveSeat).
using Resolver = bool (*)(const std::wstring& key, uint8_t seatIndex, void*& atv, ue_wrap::reflection::SlotId& atvIdx,
                          ue_wrap::FVector& loc, ue_wrap::FRotator& rot);
void SetResolver(Resolver fn);
// The same for a seat on a prop (coop/player/chair_seat), asked for every key that begins with `prefix`, a string that lives as
// long as the process. Below, "the ATV" is that prop.
void SetChairResolver(Resolver fn, const wchar_t* prefix);

// What the owner did for a slot, told to the observer after each outcome: released, attached, held (a target and no body yet)
// or failed (no live ATV, no seat transform, or an attach that did not run). `offsetCm` is the body's distance from the ATV's
// root at an attach, `onAtv` its AnimBP's seat pose and `collision` its collision, read after the outcome's own writes.
// kReleasedForFall: ReleaseForFall let go of a seated or attached body as its fall began (the body style of PeerRagdoll).
enum Outcome : int { kReleased = 0, kAttached = 1, kHeldNoBody = 2, kResolveFailed = 3, kReleasedForFall = 4 };
using Observer = void (*)(uint8_t slot, int outcome, const std::wstring& key, float offsetCm, bool onAtv, bool collision);
// Null = no call, and none of the reads. Game thread.
void SetObserver(Observer fn);

// The slot's peer sits in seat `seatIndex` of the ATV under `key`. Level-wise: the same answer again is safe (the move and
// the attach are skipped; the seat is resolved and the pose and collision written again, about six engine calls). Another
// seat of the same ATV moves the body there.
void Set(uint8_t slot, const std::wstring& key, uint8_t seatIndex);

// The slot's peer left seat `seatIndex` of the ATV under `key`. Clears the target only when it names that ATV and that seat,
// so a stale record never clears a newer one.
void Clear(uint8_t slot, const std::wstring& key, uint8_t seatIndex);

// The slot's body was just spawned: it starts from the engine's own state, and a stored target is applied now.
void OnPuppetSpawned(uint8_t slot);

// The slot's body came back from a ragdoll display (the attachment the display made is gone): a stored target is applied.
void OnBodyChanged(uint8_t slot);

// The slot's body is about to fall as a body display: when it is carried (an ATV seat held by this owner, or any attach
// parent) it is detached keeping its world transform and its collision is turned back on, so the simulating Mesh is not
// fought. The seat target stays; the fall's end (OnBodyChanged) seats it again or releases its pose. A no-op for a body
// that is not carried. Game thread.
void ReleaseForFall(uint8_t slot);

// True while the slot's body is attached to a live ATV by this owner: its pose is the ATV's, and the stream's pose is not
// written. A memory test, no engine call.
bool HoldsBody(uint8_t slot);

// A seat target is still kept for the slot, its ATV live or not. For the seat drill: an ATV's end must leave none.
bool HasTarget(uint8_t slot);

// The slot's occupant left: its target and latches are dropped. The body is destroyed by the caller.
void Forget(uint8_t slot);

// The session ended: every slot is dropped, the bodies are destroyed by the teardown.
void OnDisconnect();

}  // namespace coop::puppet_seat
