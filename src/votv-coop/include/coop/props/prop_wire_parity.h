// coop/props/prop_wire_parity.h -- SP-parity physics and collision reconciliation for
// wire-expressed props.
//
// ONE concept: make a wire-expressed prop's physics and collision state match what the game's own
// Aprop_C::init() or natural-spawn pipeline would have produced on this peer. No network logic, no
// spawn logic -- pure per-actor reconciliation, shared by the converge, fuzzy and fresh paths of
// the PropSpawn receiver. Game thread only: every function dispatches engine calls or touches
// engine objects.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::prop_wire_parity {

// True for prop classes whose locally-spawned instance lands with collision disabled (NoCollision)
// through a natural-spawn pipeline that calls spawnedNaturally(), so a wire-converged copy needs an
// explicit SetCollisionEnabled(QueryAndPhysics) restore. AmushroomSpawner_C::Spawn is the case that
// found it, by a mushroom falling through the floor. This is a fix at the symptom; the root fix,
// suppressing the client-side natural spawner, has its retirement plan in the .cpp comment.
bool IsCollisionRestoreClass(const std::wstring& cls);

// If the class needs collision restore, ForceRestoreDefaultCollision + log with the path label
// (exact-key / fuzzy / fresh-spawn) so a fall-through regression is diagnosable. No-op otherwise.
void RestoreCollisionIfNeeded(const wchar_t* pathLabel, const std::wstring& classW, void* actor);

// SP-parity kinematic reconcile: when the host prop is NOT simulating, force the client's
// pre-existing Aprop_C copy kinematic BEFORE any teleport-converge, because a kinematic body is not
// ejected when the teleport lands it in an RNG-divergent layout -- the ~320-prop penetration storm.
// Aprop_C only: GetStaticMesh is null for the chipPile and clump lineages, and driving their
// physics frees then dereferences. A no-op when the host prop IS simulating.
void ReconcileToHostPhysics(void* actor, uint8_t physFlags);

// The propspawn_flags of a live Aprop_C on THIS peer, read off the actor: the static, frozen,
// sleep, heavy and removeWOrespawn bits, kSimulatePhysics only while none of the first three holds
// and the root body is awake, so a settled prop is expressed at rest, and kLiveState. The one
// builder for every wire that carries a prop's live flags (the join snapshot and its position
// corrections, the held prop's release, the driven-prop end edge, and the births, which state
// simulation on over it). 0 for anything not an Aprop_C.
uint8_t PhysFlagsOf(void* actor);

// Whether flags read at a release edge say the body was let go asleep: not simulating, and none of static, frozen or sleep
// holds it. The game's lockObject leaves a held prop so, and it hangs where it stands (coop/props/hung_props).
bool HangsAtEdge(uint8_t physFlags);

// Only the static, frozen and sleep bits of an Aprop_C, read raw (three field reads, no engine call): what a
// cheap scan compares. 0 for anything else.
uint8_t FlagBitsOf(void* actor);

// Make this copy's frozen and sleep what `physFlags` (another peer's) say, through the game's own
// verbs: its unfreeze when the other copy is neither (a grab's awakeUnfreeze), prop_C's own setter
// when the other copy froze or slept (setPropProps, as a mount does). The base setter, since a
// subclass's override reads `active` as its own state -- a spotlight's on switch, an explosive's
// arming, the plasma TV's stick switch -- which a flag converge must not touch. Static is left
// alone -- no grab changes it. Acts only on flags read off a live prop (kLiveState), never on a
// spawn's default; only on a difference, and only on an Aprop_C, so an agreeing copy is never
// touched: a write here runs init(), which wakes the body. A verb that does not dispatch is said.
// Game thread.
void ConvergeFrozenSleep(void* actor, uint8_t physFlags);

// Make this copy's static what `physFlags` (the host's) say, when it differs: prop_C's own setter (setPropProps, so
// init() switches the collision) with the flags' static, frozen and sleep, the base one as ConvergeFrozenSleep runs it,
// since an override reads `active` as its own state and a correction cannot know the host's. The join-window correction
// is its only caller; a toolgun press reaches a copy through the override (coop/props/prop_tool_flags). Acts only on
// flags read off a live prop (kLiveState), only on a difference and only on an Aprop_C. A verb that does not dispatch
// is said. Game thread.
void ConvergeStatic(void* actor, uint8_t physFlags);

// SP-parity simulate state from the wire identity flags. Aprop_C::init() computes
// SetSimulatePhysics(NOT(static || frozen || sleep)), so a settled prop is simulate-ENABLED but
// asleep, which is what the game's PhysicsHandle grab requires -- force-kinematic mirrors were
// ungrabbable.
bool SpParitySimulate(uint8_t physFlags);

// Restore SP-parity physics AFTER a teleport-converge. Safe because the converge target is the
// host's rest pose in an identical transferred world, so the body wakes at a valid pose. Aprop_C
// only, for the same reason as ReconcileToHostPhysics.
void RestoreSpParityPhysicsAfterConverge(void* actor, uint8_t physFlags);

// Called by a path that is about to teleport a prop this peer already has (a drive's end pose, a release's pose, a
// join converge, the first pose of another peer's hold) BEFORE it writes: reads where the copy stands now and, when
// the move to `to` is 3 cm or more, tallies it under `path` (a string literal) and logs one `[PROP-CORRECT]` line
// with the prop's eid and key, the distance, and whether the body is kinematic, asleep or awake. At most 6 lines per
// 5 s; the rest are counted, and a summary line (per path: count, moves of 10 cm or more, mean, max) follows every
// 30 s. Reads the prop and writes no pose; since every path here writes the place next, it also tells the body-push poll
// that this peer is about to move the prop (body_push::Rebase) and takes a lock off the copy (coop/props/copy_lock),
// whatever the distance. Game thread.
void NoteCorrection(void* actor, const ue_wrap::FVector& to, const char* path);

// The session ended: the tallies, the line window and the summary clock start over. Game thread.
void OnDisconnect();

// Emits the summary line when 30 s have passed since the last one and a correction was tallied. Per tick, cheap.
void FlushCorrectionSummary(uint64_t nowMs);

}  // namespace coop::prop_wire_parity
