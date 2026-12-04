// coop/interactables/grime_decal_drain.h -- which of the host's slots holds the bind of which decal, and what each is sent.
//
// A client may hear no change for a decal before it holds that decal's bind (MTA's create before any sync for the element,
// reference/mtasa-blue/Server/mods/deathmatch/logic/CPerPlayerEntity.cpp). The host keeps, per slot, a bitset over the host
// range: a bit is set when a DecalBind for the eid was sent to the slot, cleared when a kEnd for it was sent there or the
// element is freed. A fall, an end and an answer go to the slots whose bit is set, and to no other. A slot is OFF until it is
// world-ready; a slot that is OFF holds no bits and is sent nothing. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::grime_decal_drain {

// Stores the session pointer. Idempotent. Game thread.
void Install(coop::net::Session* session);

// The host's world changed: every slot goes OFF and holds nothing.
void OnWorldChange();

// An element was announced: a DecalBind goes to every LIVE slot, and the bit is set. A slot the send is refused to is dropped.
void OnMint(uint16_t eid);

// An element was freed: no slot holds its bit any more.
void OnFreed(uint16_t eid);

// `change` goes to every slot whose bit for its eid is set; a kEnd clears the bit as it goes.
void SendChange(const coop::net::GrimeChange& change);

// `change` goes to `slot` alone, when it holds the bind of the eid.
void SendTo(int slot, const coop::net::GrimeChange& change);

// Whether `slot` holds the bind of `eid`.
bool Holds(int slot, uint16_t eid);

}  // namespace coop::grime_decal_drain
