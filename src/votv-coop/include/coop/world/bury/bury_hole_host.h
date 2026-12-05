// coop/world/bury/bury_hole_host.h -- the host's holes, named and told to every client.
//
// Every hole the host's game makes (a dirthole_C or its rake subclass, a susDirtHole's child excepted: the fixture lane owns that one)
// is seen at its BeginPlay, after the reveal ran, by a script-gate POST on the row the client's choke refuses (host role here). It gets
// a lane-local id (a u32, never reused in a session) and the fields a copy needs. A hole's end comes from the engine's own end of play
// (death_seam::SubscribeClass). The wire is BuryState (bury_wire is its receive boundary). The holes ride the mounds' drain: a slot is
// told no hole until its mounds' drain-done went (bury_host calls OnMoundsLive), because a hole's copy on a client never meets an
// unbound mound and never reveals, but a hole's loot and its mound's end are the mounds' and the props' own lanes.
// Gameplay layer (principle 7); game thread.

#pragma once

#include "ue_wrap/world/dirthole_hole.h"

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_hole_host {

// Stores the session pointer; on a host registers the POST watch on a hole's BeginPlay (asked once: a refusal by the gate's full table is
// final and said), on a client retires it. Idempotent: the pump calls it every tick.
void Install(coop::net::Session* session);

// HOST: the hole watch is live (the engine's name resolved into the gate's table); a hole made before this answers true is not seen by its
// BeginPlay, only named at the walk Tick makes as the watch goes live. For the bury drill's staging.
bool WatchLive();

// Every net-pump tick (HOST): forgets another world's table, says once whether the hole watch is live or dead for good (as it goes live,
// the holes that stood before it are named: a hole made earlier is not seen by its BeginPlay), subscribes the end seam until it takes,
// and runs every draining slot's rows.
//
// A slot is OFF until its mounds' drain-done. From then it is DRAINING: every living hole is snapshotted into ids, and 100 rows go out a
// tick; a birth or an end meanwhile is queued, and applied after the last row: a birth of an id not sent yet is sent once, an end of an
// id the slot was never sent is dropped (the client would hold an id it never saw). Then HoleDrainDone, and the slot is LIVE: every later
// birth and end goes to it at once. A slot that leaves, or whose send is refused, is OFF until its next mounds' drain-done.
void Tick();

// bury_host's: the slot's mounds' drain-done went, so its holes start to drain.
void OnMoundsLive(int slot);

// The slot's world-ready edge (its mound drain restarts, so its holes are forgotten) and its leave: it holds nothing.
void OnResetEdge(int slot);
void OnPeerLeft(int slot);

// The session's end: says the counts, and forgets them.
void OnDisconnect();

// The living hole this id names on the host, or null for an id the host never gave, or a hole that has ended. A client's use of a hole
// names it by this id (coop/world/bury/bury_use_host). Game thread.
void* ActorOfId(uint32_t id);

// DEV-DRILL ONLY (the bury drill, coop/dev/bury_drill_dig), game thread: a slot's hole drain, told just before its drain-done the ids it
// owes (its snapshot and the births queued meanwhile); and a living hole as it was minted, by id.
using DrainHook = void (*)(int slot, const std::vector<uint32_t>& owed);
void SetDrainHook(DrainHook hook);
bool HoleOfId(uint32_t id, ue_wrap::dirthole_hole::Hole& out);

}  // namespace coop::bury_hole_host
