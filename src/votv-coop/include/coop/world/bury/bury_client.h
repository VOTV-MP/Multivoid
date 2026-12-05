// coop/world/bury/bury_client.h -- a client's end of the host's mounds: what BuryState says reaches it here, after the receive
// boundary (coop/world/bury/bury_wire) has admitted it.
//
// The host names every mound by a lane-local id and tells a client each one in a row: its class, its place (the location's float
// bits), its yaw, its name, its age fields, and for a mound a player buried a prop in, that prop's element id. The client binds a
// row to the unbound save-loaded copy of the same class at the exact place bits (grime_decal_wire::PlaceKey; both peers loaded the
// same save, so a save-loaded mound's bits match) as it arrives. A row with no copy at its exact place waits for the drain-done; there,
// with every exact match taken, it binds to the nearest unbound copy of its class within 2 cm that holds the row's grab and name,
// else the lane spawns one, inside its apply latch, which the client's choke lets through (coop/world/bury/bury_choke). Gameplay
// layer (principle 7); game thread.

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
// The drain-done leaves the held rows to Tick, which places them (100 a frame), then sweeps every local mound no row took (a
// save-loaded mound the host no longer has), unless more than half of the client's own were left unbound: that is a bind-key
// mismatch, and nothing is destroyed.
void OnMessage(const coop::bury_wire::Message& msg);

// Every net-pump tick (CLIENT): forgets another world's table, takes the index of the save-loaded copies at this client's announce,
// buries the props bound since the last tick, places up to 100 rows held for the drain-done (the one site that places them; the
// sweep starts after the last), and destroys 100 swept copies.
void Tick();

// remote_prop::RegisterPropMirror bound `actor` as the prop of element `eid`: a mound parked for it buries it at the next tick, or at
// the mirror layer's reveal when that layer hides the copy (coop/element/mirror_defer). With nothing parked
// this is one lookup. Game thread.
void OnPropBound(uint32_t eid, void* actor);

// The host's prop snapshot ended (SnapshotComplete): a mound still parked for a prop that is not bound is said and counted as
// waiting; a prop that binds later still takes it. Game thread.
void OnPropSnapshotComplete();

// A prop's element ended on this client (the prop lane's destroy of that eid, bound or not, or a spawn that will never bind): a mound
// parked for it is parked no more, said, and the park-lost hook told. With nothing parked this is one lookup. Game thread.
void OnPropEnded(uint32_t eid);

// The session ended: a mound still parked for its prop, and not already told of, is told to the park-lost hook. Game thread.
void OnDisconnect();

// DEV-DRILL ONLY (the bury drill, coop/dev/bury_drill), each called on the game thread where it says, and none a lane's own:
// a row applied (its id, the copy, and whether the drain-done had already been applied); the game's buryItem done with a prop's copy
// (the mound's id, the prop's eid, the copy); a mound's end, before its copy is destroyed (the id, and the prop eid it waited for,
// 0 for a save-loaded copy); the drain-done applied (every row resolved, its sweep not started) and its sweep done (the sweep
// destroys 100 copies a tick; with nothing to destroy it is done at once), and the place index about to be read (once a world, at
// this client's announce or its first row, just before the index reads the game's mound list), and the rows applied up to the
// drain-done message (their count and the sum of bury_wire::PlaceHash of each row's place, as DigestBound sums it), told when the
// message arrives: the host's rows sent after its done are applied before this client's drain-done finishes, and are not in it.
using RowHook = void (*)(uint32_t id, void* actor, bool afterDrain);
using BuriedHook = void (*)(uint32_t id, uint32_t propEid, void* prop);
using GoneHook = void (*)(uint32_t id, uint32_t propEid);
using DrainDoneHook = void (*)();
using SweepDoneHook = void (*)();
using IndexHook = void (*)();
using AppliedHook = void (*)(uint32_t count, uint64_t digest);
using PropBoundHook = void (*)(uint32_t eid, void* actor);
using ParkLostHook = void (*)(uint32_t id, uint32_t propEid);   // the park of a grab mound ended with its prop absent (the prop drain's end, the prop's eid ending, or the session's)
void SetRowHook(RowHook hook);
void SetBuriedHook(BuriedHook hook);
void SetGoneHook(GoneHook hook);
void SetDrainDoneHook(DrainDoneHook hook);
void SetSweepDoneHook(SweepDoneHook hook);
void SetIndexHook(IndexHook hook);
void SetAppliedHook(AppliedHook hook);
void SetPropBoundHook(PropBoundHook hook);   // a prop copy of the host's bound (the dig_reveal arm's loot)
void SetParkLostHook(ParkLostHook hook);

// DEV-DRILL ONLY: the mounds this client holds for the host's rows (bound save-loaded copies and spawned ones, live now): their
// count and the sum of bury_wire::PlaceHash of each row's own place, so a copy the near pass bound stands in the sum at the place
// its row names.
void DigestBound(uint32_t& count, uint64_t& digest);

// DEV-DRILL ONLY: this world's counts of the rows bound (exact or near), the copies spawned, the local copies the sweep destroyed
// (`swept`) and has queued (`queued`), the save-loaded copies held when the first row came, and the rows the near pass bound.
struct JoinCounts {
    uint32_t bound = 0, spawned = 0, swept = 0, queued = 0, local = 0, nearBound = 0;
};
void CountsOf(JoinCounts& out);

// DEV-DRILL ONLY: whether `actor` (a live mound) is in the sweep queue the drain-done built, not yet destroyed.
bool SweepQueueHolds(void* actor);

// Divergence from MTA, whose client creates the element from the add packet the server builds for a joiner
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723 Packet_EntityAdd): the client already holds its own
// copy of each save mound, so a create would double every one; MTA names the world a client loaded from its own game data by
// model and a radius, not by id (the building removals of CPacketHandler.cpp:2662-2673; reference/mtasa-blue/Client/game_sa/CBuildingRemovalSA.cpp:57-73 takes the
// instance of the model within the removal's radius). The lane binds the exact place bits of every row first and then, for the rows
// left, the nearest copy within 2 cm of the same grab and name, so a float's last bit never leaves a copy standing beside its row's
// spawn, and a row never takes the copy another row's place names.

}  // namespace coop::bury_client
