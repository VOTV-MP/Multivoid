// coop/world/bury/bury_client.h -- a client's end of the host's mounds: what BuryState says reaches it here, after the receive
// boundary (coop/world/bury/bury_wire) has admitted it.
//
// The host names every mound by a lane-local id and tells a client each one in a row: its class, its place (the location's float
// bits), its yaw, its name, its age fields, and for a mound a player buried a prop in, that prop's element id. The client binds a
// row to the unbound save-loaded copy of the same class at the exact place key (grime_decal_wire::PlaceKey; both peers loaded the
// same save, so a save-loaded mound's bits match); a row with no such copy spawns one, inside the lane's apply latch, which the
// client's choke lets through (coop/world/bury/bury_choke). Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::bury_client {

// One admitted BuryState message from the host (CLIENT).
//
// A row: where grime keeps an element PENDING for a decal that may enter its index later, a mound has no later source, since
// after the world is announced the client's own game makes none; so a row with no copy spawns one. A mound a player buried a prop
// in is parked until that prop's copy is applied, and then the game's own buryItem is called once with it. An end destroys the
// bound copy. A pull-out replays the reveal's prop part on the copy (pullOut, the hole's own setPropProps, digUp); the end
// follows on the same ordered lane. An op naming an id the client never bound is dropped and counted.
// The drain-done sweeps every local mound no row took (a save-loaded mound the host no longer has), unless more than half of the
// client's own were left unbound: that is a bind-key mismatch, and nothing is destroyed.
void OnMessage(const coop::bury_wire::Message& msg);

// Every net-pump tick (CLIENT): forgets another world's table.
void Tick();

// remote_prop::RegisterPropMirror bound `actor` as the prop of element `eid`: a mound parked for it takes it. With nothing parked
// this is one lookup. Game thread.
void OnPropBound(uint32_t eid, void* actor);

// The host's prop snapshot ended (SnapshotComplete): a mound still parked for a prop is said and counted, never patched. Game thread.
void OnPropSnapshotComplete();

// Divergence from MTA, whose client creates the element from the add packet the server builds for a joiner
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723 Packet_EntityAdd): the client already holds its own
// copy of each save mound, so a create would double every one; MTA names the world a client loaded from its own game data by
// model and place, not by id (the building removals of CPacketHandler.cpp:2662-2673).

}  // namespace coop::bury_client
