// coop/props/copy_lock.h -- a copy of another peer's prop held at its pose while its body goes on simulating.
//
// A parked copy (coop/props/prop_park) has its simulation off, and the game lets a hand take only a simulating body. A
// locked one is held by the body's axis lock (ue_wrap/engine/body_lock) and answers the game as a free one does. Two hold
// copies so: the row of a drive that moves the copy (prop_drive_stream) and, on a client, a part of the base computer at
// rest. The lock goes ahead of whatever needs the body free: a hand, a park, this peer's claim, its hit on a copy no row
// moves, another lane's write to the copy, the actor's end and the session's. Each gives the body its own settings back. A
// player who walks into a locked copy does not move it. No lock is made on a host. [dev] copy_lock_off: no copy takes a
// lock. Game thread.

#pragma once

#include <cstddef>

namespace coop::copy_lock {

// Whether a copy may be held by the lock: its root is the static mesh `mesh` and simulates, it is attached to no actor,
// and no Character is attached to it.
bool Holdable(void* actor, void* mesh);

// The lock where `actor` stands now, made anew when the pose has changed since it was made. A pose kept at rest is
// forgotten: a row holds the copy from here. False when the body took no lock.
bool Lock(void* actor, void* mesh);

// The lock goes, the body's settings are given back, and a pose kept at rest is forgotten. Nothing for a copy without one.
void Unlock(void* actor, const char* why);

// CLIENT, after a resting End or a snapshot's converge: a part of the base computer that is Holdable is held at the pose
// it stands at, for as long as it rests. A hit this client's player made and the host refused leaves it free until the
// host's next row for it ends.
void HoldAtRest(void* actor);

// Whether `actor` is held at rest now, its lock on, and how many props are. For the drill of the computer's parts.
bool HeldAtRest(void* actor);
size_t HeldAtRestCount();

// How far a copy under a row stands off the pose its lock was made at, kept as the session's worst. Called by its drive
// ahead of each write, where the physics has had its turn since the lock. Nothing for a copy without one.
void MeasureSlip(void* actor);

// Per tick: a held copy a hand took (`inAHand` says so), or one that is gone, is let go; the slip of the parts held at rest
// is measured.
void Tick(bool (*inAHand)(void* actor));

// The session ended: every lock goes, and the session's counts are said in one line, as they are at each doubling of the
// locks made from 1024 on.
void OnDisconnect();

}  // namespace coop::copy_lock
