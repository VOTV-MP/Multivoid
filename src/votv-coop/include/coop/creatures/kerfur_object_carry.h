// coop/creatures/kerfur_object_carry.h -- a client's take_object: what it hands an Omega, and what it takes back.
//
// The game's take_object gives the Omega the item in the player's hand, or, when it carries something, puts that into
// the player's inventory. Both halves write the player who pressed, who on the host is a puppet. A client's press is a
// relayed command (coop/creatures/kerfur_command) that carries the record of the item in its hand.
//   Give: the host runs the game's own verb with a copy of that item in the puppet's hand (coop/player/hand_carry) and
//   answers that it was consumed, on which the client's own item ends.
//   Take back: the host runs the game's dropObject, which puts the carried thing into the world as an ordinary prop, and
//   answers with its element id once it lies at rest; the client then pockets it as any prop, through that lane's own ask. A
//   full inventory, or a refusal, leaves it at the Omega's feet, and it is never in two places.
// The Omega's own state says which half runs. The carried prop is the host's: it has a key of its own, not the item's. A
// container is refused, since its contents do not travel in the record. Game thread.

#pragma once

#include "coop/player/hand_carry.h"

#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::kerfur_object_carry {

// CLIENT, at the seat: the item in the local hand, captured; nothing when the hand is empty, holds a container or has no
// record.
std::optional<coop::hand_carry::Capture> CaptureHeld();

// HOST: a take_object's record at its arrival, by the hand carry's own judge and the container rule.
coop::hand_carry::TailVerdict JudgeTail(const ue_wrap::save_record::SaveRecord& tail, uint8_t slot, uint64_t arrivalMs,
                                        const char** why);

// HOST: `slot`'s take_object on `omega`, judged by kerfur_command already (reach, job, kill mode, the record).
void Run(coop::net::Session* session, uint32_t eid, void* omega, uint8_t slot, uint32_t requestId,
         const ue_wrap::save_record::SaveRecord* given);

// CLIENT: the host's answer to a take back: the prop to pocket.
void OnReturned(uint32_t propEid);

// HOST: answer each take back once its prop is at rest. CLIENT: pocket a returned prop once its copy is here.
void Tick(coop::net::Session* session);

void OnDisconnect();

}  // namespace coop::kerfur_object_carry
