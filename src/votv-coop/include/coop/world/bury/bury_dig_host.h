// coop/world/bury/bury_dig_host.h -- the host's judge of a client's dig. A client's own game made a hole for its shovel or rake and
// asked the host for it (coop/world/bury/bury_dig_client); the ask names the hole's class, place, rotation and scale. The host makes
// the hole itself, so its BeginPlay (the reveal) runs here and its loot is the prop pipeline's, only when the ask passes, in this order:
//   the sender's hand: the hold it announced ahead of the ask is applied first (hand_item::ApplyOwedNow), then its history must show
//     prop_shovel_C for a plain hole, prop_rake_C for a rake's, within the hand lane's pace (hand_carry::kHandLagMs);
//   the place within 500 cm of the sender's puppet (coop/element/intent_authority: its reach, and its pose pad);
//   at least 300 ms since that sender's last granted dig;
//   fewer than 64 living holes of that sender's digs;
//   the ground at the place, traced again here by the dig's own conditions (ue_wrap/world/dirthole_hole GroundAt), with the hit near the
//     asked place; the matType is the host's own read of the ground, not the ask's.
// A refusal is counted, said (once per sender per ten seconds) and answered with BuryAnswer Refused(reason). A grant is not answered:
// the host's hole is the effect. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

// Divergence from MTA, whose server runs a client's event only if the event was registered remotely triggerable and judges its
// arguments itself (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2663-2711): here the ask is one fixed kind, and what the
// server's check is for a registered event is this judge's order. A dig's own state (the tool, the place) is read from the host's own
// copies of the sender, as MTA's server reads a player's own element, never from the ask.

namespace coop::bury_dig_host {

// Stores the session pointer (the judge and its reply read it).
void Install(coop::net::Session* session);

// One admitted BuryAsk from client slot `slot` (HOST).
void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask);

// The session's end: says what this session judged, and forgets it.
void OnDisconnect();

}  // namespace coop::bury_dig_host
