// coop/building/building_nail.h -- a nail the host builds, as every peer holds it.
//
// HOST: a nail's birth and every state carry its suffix, read at the send (SuffixOf): the element ids of its two ends and
// of the actor it is attached to, and its transform relative to that actor. A body that changes the nail's record (its
// broken body, its addDamage) marks it changed (building_birth::MarkChanged).
// CLIENT: a copy is LINKED from that suffix: the game resolves the copy's two end keys to this peer's mirrors
// (processKeys) once both ends are bound here, and the copy is attached to the element the host's is attached to, at the
// host's relative transform. An end whose birth is not here yet is waited on by event, never by a clock: its element id is
// marked deferred in coop/element/bind_wait and ONE hold per end id replays when the end binds; an end that never binds
// (destroyed, the world changed) leaves the copy unlinked where it stands. A client's nail whose ends are both props holds
// no PhysX constraint: the host's is the only one, and it streams the pair through the constraint join
// (coop/props/prop_drive_join); a nail pinned to anything else keeps its own. A client's nails are inert: the destroy of
// an end no longer destroys one (d1, d2), addDamage is cancelled (a swing's own is also claimed and asks the host,
// coop/building/hit_target_building), and the broken body is cancelled (the host's break crosses as a state), so the host's
// destroy and states are the only changes. Game thread.

#pragma once

#include "coop/building/building_state.h"

#include <cstdint>

// MTA links an attach in a second pass over the entities of ONE add packet and drops an AttachElements whose target is
// absent (the client's CPacketHandler.cpp:4254-4274 and CElementRPCs.cpp:326-330). DIVERGENCE: a nail's ends ride other
// kinds and lanes at their own budgets, so the link is held ACROSS packets, by event, on the end's element id. The deferred
// mark that holds it also makes another lane's message for that id wait for its bind, where MTA drops what names a missing
// element (CRPCFunctions.cpp:156-164). A parent that is neither end is not waited on: the copy stays where it is, as MTA
// drops an attach whose target is absent.
//
// LIMIT, until P3 (a client's nail act is a request the host performs): a client's own nail acts are inert, its tools'
// under building_inert and a nail's own bodies here, so a client cannot build, drive in, damage or destroy any nail.

namespace coop::building_nail {

// ---- host ----

// `nail`'s suffix as it stands now. An end or an attachment that is no element (a None key, level geometry, the
// Landscape, a tree) reads as 0. False when the nail's ends, attachment or root cannot be read.
bool SuffixOf(void* nail, coop::building_state::NailSuffix& out);

// Whether `nail` has an end that is a prop the host has not expressed yet (it waits in host_spawn_watcher's queue, so
// it has no element id): the nail is sent at a later drain, not with that end as 0. False for any other nail and for an
// end that has no element for another reason (level geometry, a None key, a tree), which are sent as 0.
bool EndPending(void* nail);

// ---- client ----

// A nail copy took the host's record (building_apply). `built`: this client made the copy for the host's birth, so it
// has never been linked; a copy bound by the join's adoption was linked by the game's own load, and is linked again only
// if its ends are not the suffix's. Waits on the ends not bound here, links the copy when both are, and attaches it.
// `broken`: the record says the host's nail is broken; when that is new for the copy, a pin it holds is broken here too.
void OnApplied(uint32_t nailEid, void* actor, const coop::building_state::NailSuffix& suffix, bool broken, bool built);

// building_adopt bound a joiner's own nail to the host's id: the client holds no constraint between two props.
void OnAdopted(void* actor);

// The copy's row ended (the death seam): its table entry and the holds only it waited on go.
void OnCopyEnd(uint32_t nailEid);

// building_apply will not build the piece `endEid` here (the host destroyed it while it waited, or its adoption was refused
// or unresolved, or its spawn failed): the hold and the mark this module took for it are dropped and unmarked, and the id is
// remembered until the world changes: a nail that names it later is left unlinked and takes no hold. The copies that waited
// on it stay unlinked where they stand.
void OnEndGivenUp(uint32_t endEid);

// This client announced its world to the host: ONE sweep of the live nails breaks the constraint of every nail between
// two props, the nails the game built before the session could see them.
void OnClientWorldReady();

// Registers the watches on the nail's bodies, once. Idempotent.
void InstallWatches();

// The session ended or the world changed: the table, the holds and the marks this module took go.
void Clear();

// Whether the copy of the host's nail `nailEid` is linked (its ends resolved, its attachment set), and how many end
// holds this process has taken (a drill reads both).
bool IsLinked(uint32_t nailEid);
uint32_t HoldsTaken();
// Whether a state or birth of the host's nail `nailEid` has been applied here and its copy is in the table (linked or on its
// way to it): a copy the join bound with no state behind it is not.
bool Tracks(uint32_t nailEid);

// ---- both ----

// Whether `prop` is pinned: unbroken nails lead from it, through props nailed to props, to an end that is no prop (the
// world, a wall, the Landscape). An end with no actor is the world only on a nail the game marked driven into it (its
// `nailed` and `static`); an unpaired nail's empty end pins nothing. A pinned prop is no player's to carry or push:
// the host refuses a client's hold and sync claim of one, and a client lets its own grab of one go. A prop
// nailed only to props is not pinned. `election`: the asker is a syncer's election (a swing or a throw), whose guard the
// nail drill's red turns off apart from the others'.
bool Pinned(void* prop, bool election = false);

namespace selftest {
// The three reads and actions the link makes on the engine, replaceable by building_nail_selftest. Defaults: an end is
// bound when the registry holds a live actor for its id, a copy is live while its actor is, and the link is the nail's
// processKeys. SetHooks(nullptr) restores them, and the module's counters (holds taken, copies linked, constraints
// broken) to what they were when the hooks were set.
struct Hooks {
    bool (*endBound)(uint32_t endEid);
    bool (*copyLive)(uint32_t nailEid);
    bool (*link)(uint32_t nailEid);
};
void SetHooks(const Hooks* hooks);
}  // namespace selftest

}  // namespace coop::building_nail
