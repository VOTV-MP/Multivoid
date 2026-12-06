// coop/world/bury/bury_use_client.h -- a client's use of a hole is an ask of the host, with its hand's item. A hole's own verb
// (dirthole_C::playerUsedOn) fills it with a dirtball and buries any other item in it, reading the player's held actor. On a client
// the hole is a copy of the host's (coop/world/bury/bury_hole_client), whose end is the host's word, so the host runs the verb:
//   the use: a script-gate PRE on playerUsedOn of a hole copy cancels the call and sends BuryAsk Use naming the host's hole id, then the
//     held item's record (coop/player/hand_carry, BuryCarry chunks) under the same request id, and keeps the pledge. Only the local
//     player's call is asked; any other caller of a copy on a client is cancelled and counted. One use of an item is in flight at a time,
//     and the open requests are a table that never evicts a use's pledge (a use finding it full is not asked, said and counted). An item
//     with no record (a held dirtball is no prop_C) is not asked, counted and said.
//   the box overlap: a PRE on the hole's box overlap event cancels it on a copy for a dirtball or a chipType 9 clump, so a copy never
//     fills here. A ball meets the host's hole by the host's own physics, and the hole's end reaches this client as the host's HoleGone.
// The host answers Consumed (the verb took the item: the client destroys the item it pledged through the game's destroy, if its hand
// still holds it) or Refused (the reason's fixed text is shown, none for a filter refusal, whose game hint already came through the
// requester's scope; the client keeps its item). The burial, the grab mound and the hole's end reach this client as the host's own props,
// mounds and HoleGone. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include "ue_wrap/actors/save_record.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_use_client {

// Stores the session pointer and, on a client, registers the two watches (each goes live once the game thread resolves its name); on a
// host they are retired if an earlier client session left them. Idempotent: the pump calls it every tick.
void Install(coop::net::Session* session);

// Every net-pump tick: says once whether each watch is live or dead for good.
void Tick();

// One admitted BuryAnswer Consumed (CLIENT): the held item the request carried is destroyed here. An answer naming no use of this
// client's is dropped and counted.
void OnConsumed(uint32_t requestId);

// One admitted BuryAnswer Refused (CLIENT): true when it names a use of this one (its reason is shown, the item is kept), false for an
// id that is not, which the dig's lane then looks up.
bool OnRefused(const coop::bury_wire::Answer& answer);

// The session's end: says the counts, and forgets them and the open requests.
void OnDisconnect();

// DEV-DRILL ONLY (the bury drill, coop/dev/bury_drill_use, and the hostile drill, coop/dev/hostile_drill_bury_use), game thread: a use
// of the hole `holeId` with `record` as its carried item, sent as the lane sends its own and held as an open request (no pledge): the
// request id, or 0 when the link refused it. A hook told of each admitted answer to this client's use, before the lane acts on it.
uint32_t SendUse(uint32_t holeId, const ue_wrap::save_record::SaveRecord& record);
using AnswerHook = void (*)(uint32_t requestId, bool consumed, uint8_t reason);
void SetAnswerHook(AnswerHook hook);
// A hook told of each ask the lane itself sent (a use), with its request id, right after the send: the drill that judges its own answers
// records the ids of the asks it caused.
using AskHook = void (*)(uint32_t requestId, uint32_t holeId);
void SetAskHook(AskHook hook);

}  // namespace coop::bury_use_client
