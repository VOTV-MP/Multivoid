// coop/world/bury/bury_host.h -- the host's mounds, named and told to every client.
//
// Every mound the host's world holds (a dirthole_item_C and its two subclasses) is named by a lane-local id (a u32, never reused
// in a session) the first time the lane meets it: at a slot's drain, which walks the game's own list of them
// (gamemode->allDirtholeItems), or at a birth the host spawn watcher reports (its second family, after the building lane's). The
// table is keyed by actor and deduped. A mound's end comes from the engine's own end of play (death_seam::SubscribeClass), and
// its pull-out from the game's own pullOut, watched at the script gate. The wire is BuryState (bury_wire is its receive
// boundary). Gameplay layer (principle 7); game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_host {

// Stores the session pointer; registers the watcher's family, and the watch on the game's pullOut. Idempotent. Game thread.
void Install(coop::net::Session* session);

// Every net-pump tick (HOST): forgets another world's table, subscribes the end seam until it takes, and runs every draining
// slot's rows.
//
// A slot is OFF until its world-ready edge. From the edge it is DRAINING: the held list is snapshotted into ids, and 100 rows go
// out a tick; a birth, an end or a pull-out meanwhile is queued, and applied after the last row: a birth of an id not sent yet is
// sent once, an end or pull-out of an id the slot was never sent is dropped (the client would hold an id it never bound). Then
// MoundDrainDone, and the slot is LIVE: every later birth, end and pull-out goes to it at once. A slot that leaves, or whose
// send is refused, is OFF again until its next edge. MTA's server sends a joiner every element it holds in one add packet, then
// the changes (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1438); the pace is grime_decal_drain's (our reliable
// datagram carries 228 bytes, and a join's thousand rows in one frame would cost it).
void Tick();

// The slot's world-ready edge: its table of what it was sent is cleared, and it starts to drain. Called by the connect replay.
void OnResetEdge(int slot);

// The slot left: it holds nothing.
void OnPeerLeft(int slot);

}  // namespace coop::bury_host
