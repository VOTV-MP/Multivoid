// coop/world/bury/bury_hole_client.h -- a client's end of the host's holes: what BuryState says of a hole reaches it here, after the
// receive boundary (coop/world/bury/bury_wire) has admitted it.
//
// The host names every hole by a lane-local id and tells a client each one in a row: its class, matType, place, rotation, scale and age.
// The client spawns the copy inside the bury apply latch, with its class, matType and scale, and sets its life to what the host's has
// left (300 less the age). The copy's BeginPlay is the reveal, which the client's choke cancels and keeps (coop/world/bury/
// bury_hole_choke), so a copy never reveals: its loot is the host's, and arrives as the prop pipeline's. A hole's end destroys its copy.
// An op naming an id the client never held is dropped and counted. Gameplay layer (principle 7); game thread.
//
// Divergence from MTA, whose client creates the element from the add packet the server builds, minus the client's own holes, which the
// choke refuses and, for its player's dig, asks of the host (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723).

#pragma once

#include "coop/world/bury/bury_wire.h"

#include <cstddef>
#include <cstdint>

namespace coop::bury_hole_client {

// One admitted hole op of BuryState from the host (CLIENT): HoleBorn, HoleGone or HoleDrainDone.
void OnMessage(const coop::bury_wire::Message& msg);

// Every net-pump tick (CLIENT): forgets another world's table.
void Tick();

// The session's end: says the counts, and forgets them.
void OnDisconnect();

// The host's id of the hole copy `actor` is, or 0 when it is no copy this client holds (a hole of its own, a susDirtHole's child). The use
// of a hole names it by this id (coop/world/bury/bury_use_client). A walk of the copies: a hole's use is a click, never a tick.
uint32_t IdOfCopy(void* actor);

// The host's end of a hole copy this client held, told after the copy is destroyed (the id the host named it by): the use lane
// clears a granted fill's open request by it, and the bury drill reads its hole's end. The table of subscribers is fixed; a subscriber
// is added once and never removed, and a second Subscribe of the same function is a no-op. False when the table is full.
using GoneHook = void (*)(uint32_t id);
inline constexpr size_t kMaxGoneSubscribers = 2;
bool SubscribeGone(GoneHook hook);

// DEV-DRILL ONLY (the bury drill, coop/dev/bury_drill_dig and the hostile drill), each called on the game thread where it says: a copy
// spawned (the hole's id and actor), and the hole drain-done applied (the rows the host said). DigestHeld: the copies this client holds
// that are still alive, their count and the sum of HoleHash of each one's id and place bits. FailedCopies: the rows of this world whose
// copy could not be made (a class that did not load, a spawn the engine refused). DrainApplied: the host's hole drain-done has been applied
// in this world (every row the host sent a draining slot, those queued behind the drain included, arrived before it).
using BornHook = void (*)(uint32_t id, void* actor);
using DrainDoneHook = void (*)(uint32_t rows);
void SetBornHook(BornHook hook);
void SetDrainDoneHook(DrainDoneHook hook);
void DigestHeld(uint32_t& count, uint64_t& digest);
uint64_t HoleHash(uint32_t id, const float (&place)[3]);
uint32_t FailedCopies();
bool DrainApplied();

}  // namespace coop::bury_hole_client
