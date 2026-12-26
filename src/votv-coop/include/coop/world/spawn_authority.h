#pragma once

// coop/world/spawn_authority.h -- the ONE owner of client-side shared-world spawner suppression.

// INVARIANT: a connected CLIENT ticks NO shared-world spawner and rolls NO shared-world spawn RNG; shared-world content
// arrives ONLY via the host wire (npc_sync / world_actor / the prop mirrors), or it is not shared: a spawner whose product
// has no mirror yet runs on every peer, as the bp7 spawner does (measured), and the sus hole's, whose holes are the host's.
// The shared birth rule (coop/world/shared_births) stands behind: a body with no row bears nothing shared.

// ONE table: each row is a body a client must not run, a spawner's entry function, its tick or one entry of its
// ubergraph, refused at the script gate by a watch keyed on the row's class and function names. So a row holds
// for every instance, a late one included, on every dispatch route of the game thread (the gate fires
// there, and every spawner body runs there), and for a class the game re-creates with each world; the
// refusal is gated on an active client session, so the host and solo play run every body and a
// session's end has nothing to restore. A joining client's session starts in the menu world, so that
// world's spawners (a cockroach master among them) are refused too while the save downloads, behind
// the loading curtain, in a world the load then discards. Which classes are refused, and which are
// left running because their anchor is the LOCAL player, is the table in docs/npcs-and-kerfur.md,
// "Which spawners a client refuses".

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::spawn_authority {

// Register the table's watches, once for the process (this module never retires them), and store
// `session` for the refusal's gate. Called at the session's start, ahead of a joining client's world
// load: the lanes' own Install waits for the local pawn, and nothing orders the pawn before the
// world's first tick, so a watch registered there could let the first spawner ticks through. Each
// watch goes live once the game thread resolves its names, and refuses while the session holds the
// gate, which it does from its first tick. Any thread (the start runs on the timeline thread).
//
// A class is added to the table only once its product has a mirror: refusing a spawner whose output
// nothing replaces just deletes the content. A spawner that reaches its work through a timer delegate
// is refused by a row on the delegate's handler, as the cockroach master's timers and the beehive
// ticker's spawn are. One that waits in a Delay is refused at its tick when its graph has no other root,
// since every resume is then scheduled from the tick: the mannequin spawner's reap and its spawn are
// exclusive branches of that one entry. A body whose wait must be kept and whose resume alone mints is refused
// by a row naming the resume's entry in the ubergraph, as the Erie hold's is.
// Discovery of new classes stays with the ini-gated rng_roll_census, not this module.
void Install(coop::net::Session* session);

// Whether this process holds a running CLIENT session: the gate of every refusal in the table, and of the
// other client-only seams that must not bleed into single player or a host. The running flag flips true in
// the session start and false in the stop, which every disconnect path reaches. Any thread.
bool IsActiveClientSession();

// How many calls the row tagged `tag` (its entry in the table, e.g. "deerSpawner.ReceiveTick") has refused on this client, 0
// for an unknown tag. Read-only, for the drills. Game thread.
uint64_t RefusalCount(const char* tag);

}  // namespace coop::spawn_authority
