// coop/world/bury/bury_host.h -- the host's mounds, named and told to every client.
//
// Every mound the host's world holds (a dirthole_item_C and its two subclasses) is named by a lane-local id (a u32, never reused
// in a session) the first time the lane meets it: at a slot's drain, which walks the game's own list of them
// (gamemode->allDirtholeItems), or at a birth the host spawn watcher reports (its second family, after the building lane's). The
// table is keyed by actor and deduped. A mound's end comes from the engine's own end of play (death_seam::SubscribeClass), and
// its pull-out from the game's own pullOut, watched at the script gate. The wire is BuryState (bury_wire is its receive
// boundary). Every mound gets a row: a name past the row's bound crosses cut at a character boundary; a field that did not read is asked again at
// the next tick (a drain's row, or a birth) and then crosses as its default (counted); a grab mound whose prop has no element id yet waits, and is sent
// when the prop lane mints it (prop_element_tracker::SubscribeHostPropExpressed). Gameplay layer (principle 7); game thread.

#pragma once

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_host {

// Stores the session pointer; registers the watcher's family and the watch on the game's pullOut, and on a host takes a slot of the
// prop lane's mint subscribers. Idempotent. Game thread.
void Install(coop::net::Session* session);

// Every net-pump tick (HOST): forgets another world's table, subscribes the end seam until it takes, and runs every draining
// slot's rows.
//
// A slot is OFF until its world-ready edge. From the edge it is DRAINING: the held list is snapshotted into ids, and 100 rows go
// out a tick; a birth, an end or a pull-out meanwhile is queued, and applied after the last row: a birth of an id not sent yet is
// sent once, an end or pull-out of an id the slot was never sent is dropped (the client would hold an id it never bound). Then
// MoundDrainDone, held while a grab mound of the snapshot waits for its prop's element id, until the prop lane's snapshot for the
// slot is complete (its SnapshotComplete went out; a row still waiting then is counted as a give-up), and the slot is LIVE:
// every later birth, end and pull-out goes to it at once. A slot that leaves, or whose send is refused, is OFF until its next edge.
//
// MTA's server sends a joiner every element in one add packet (reference/mtasa-blue/Server/mods/deathmatch/logic/CMapManager.cpp:195),
// then the changes; its net layer splits it and the client's handler shows the progress
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2682-2702). A drain spans frames, so the lane queues what
// happens meanwhile; its pace is grime_decal_drain's (the reliable datagram carries 228 bytes).
void Tick();

// The slot's world-ready edge: its table of what it was sent is cleared, and it starts to drain. Called by the connect replay.
void OnResetEdge(int slot);

// The slot left: it holds nothing.
void OnPeerLeft(int slot);

// The session's end: says how many mounds ended by their level streaming out, and forgets the count.
void OnDisconnect();

// DEV-DRILL ONLY (the bury drill, coop/dev/bury_drill): a birth the family drain met, called with its id and actor before the row
// goes to any slot; a slot's drain, called just before its drain-done with the ids the drain owes it (its snapshot and the
// births queued meanwhile); and the live actor of an id, or null. Game thread.
using BirthHook = void (*)(uint32_t id, void* actor);
using DrainHook = void (*)(int slot, const std::vector<uint32_t>& owed);
void SetBirthHook(BirthHook hook);
void SetDrainHook(DrainHook hook);
void* ActorOfId(uint32_t id);

}  // namespace coop::bury_host
