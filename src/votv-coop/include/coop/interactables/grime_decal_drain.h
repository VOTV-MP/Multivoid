// coop/interactables/grime_decal_drain.h -- which of the host's slots holds the bind of which decal, and what each is sent.
//
// A client may hear no change for a decal before it holds that decal's bind (MTA's create before any sync for the element,
// reference/mtasa-blue/Server/mods/deathmatch/logic/CPerPlayerEntity.cpp:186 CreateEntity, :213 DestroyEntity, :180
// IsVisibleToPlayer; a joiner is sent nothing until its list, CGame.cpp:1400 SetDoNotSendEntities). The host keeps, per slot, a
// bitset over the host range: a bit is set when a DecalBind for the eid was sent to the slot, cleared when a kEnd for it was sent
// there or the element is freed. A fall, an end and an answer go to the slots whose bit is set, and to no other.
// Divergence: MTA keeps the same relation per ENTITY, the set of players it is visible to (CPerPlayerEntity::m_Players); one 4 KiB
// set per slot clears in one step at a reset edge or a leave, and the host range is dense.
// A slot is OFF until its reset edge (its world-ready edge, again at a re-announce). From the edge it is DRAINING: every
// announced element is queued as a row, 100 a tick; an element minted meanwhile is appended, and a draining slot gets no live
// bind. When the queue is empty and a scan pass that began after the edge has completed, the slot is sent DecalDrainDone and is
// LIVE: every later mint is a bind to it at once. A slot that leaves, or whose send is refused, is OFF again and holds nothing.
// Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::grime_decal_drain {

// Stores the session pointer. Idempotent. Game thread.
void Install(coop::net::Session* session);

// The slot's reset edge: its bits and queue are cleared and it starts to drain. Called by the connect replay.
void OnResetEdge(int slot);

// The slot left: it holds nothing.
void OnPeerLeft(int slot);

// The host's world changed: every slot goes OFF and holds nothing.
void OnWorldChange();

// One tick of every draining slot's rows and its drain-done.
void Tick();

// An element was announced: a DecalBind goes to every LIVE slot and sets its bit; a DRAINING slot has the id queued.
void OnMint(uint16_t eid);

// An element was freed: no slot holds its bit any more.
void OnFreed(uint16_t eid);

// `change` goes to every slot whose bit for its eid is set; a kEnd clears the bit as it goes.
void SendChange(const coop::net::GrimeChange& change);

// `change` goes to `slot` alone, when it holds the bind of the eid.
void SendTo(int slot, const coop::net::GrimeChange& change);

// Whether `slot` holds the bind of `eid`.
bool Holds(int slot, uint16_t eid);

// DEV-DRILL ONLY (the join arms, host row grime_drain_hold): a draining slot sends no row after its queue is filled until the drill
// releases it. HoldingDrain says a slot is draining and held; ReleaseHold lets every drain run (once per host world); DrainsDone
// counts the drain-dones sent since the process began. Game thread.
bool HoldingDrain();
void ReleaseHold();
uint32_t DrainsDone();

}  // namespace coop::grime_decal_drain
