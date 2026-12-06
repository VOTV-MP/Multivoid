// coop/world/bury/bury_dig_host.h -- the host's judge of a client's dig. A client's own game made a hole for its shovel or rake and
// asked the host for it (coop/world/bury/bury_dig_client); the ask names the hole's class, matType and place. The host makes the hole
// itself, at its own trace's hit, at the game's dig scale of 1 and in the rotation the game's dig derives from the ground's normal and
// the digger's forward vector, so its BeginPlay (the reveal) runs here and its loot is the prop pipeline's, only when the ask passes,
// in this order (an ask past the sender's ask budget, 4 a second, never reaches it: counted, said once, dropped unanswered):
//   the sender's hand: the hold it announced ahead of the ask is applied first (hand_item::ApplyOwedNow), then its history must show
//     prop_shovel_C for a plain hole, prop_rake_C for a rake's, within the hand lane's pace (hand_carry::kHandLagMs);
//   the place within 500 cm in total of the sender's puppet (the game's own reach is 200 cm; no pose pad is added);
//   at least 300 ms since that sender's last granted dig;
//   fewer than 64 living holes of that sender's digs;
//   the ground at the place, traced again here by the dig's own conditions (ue_wrap/world/dirthole_hole GroundAt), with the hit near the
//     asked place; the matType is the host's own read of the ground, not the ask's.
// A refusal is counted, said (once per sender per ten seconds) and answered with BuryAnswer Refused(reason). A grant is not answered:
// the host's hole is the effect. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

// MTA's shape for a fixed-kind request the server judges in C++ and answers is Packet_Vehicle_InOut, CGame.cpp:3018-3365 in
// reference/mtasa-blue/Server/mods/deathmatch/logic: it refuses an unspawned sender or a bad target with a failed reply (:3042, :3098),
// gates on the server's own state (:3103) and on the distance between two positions the server holds (:3117-3133), answers a refusal
// with its reason (:3355-3361) and broadcasts a grant (:3196-3198). Packet_Bulletsync (:2529-2578) takes a client's claimed shot only
// when the weapon is in the server's copy of the player and the claim is within the server's own range plus a margin. Here the tool is
// the host's history of the sender's hand and the distance is measured to the sender's puppet; the ask's place is the one claimed
// number, and it is held against the host's own trace of the ground. The pace and the count have no MTA counterpart: MTA gates by an
// action state the host cannot read here, and Source bounds a client's command rate by a budget (sv_maxusrcmdprocessticks,
// reference/source-sdk-2013/src/game/server/player.cpp:3392-3414).

namespace coop::bury_dig_host {

// Stores the session pointer (the judge and its reply read it).
void Install(coop::net::Session* session);

// The distance of `at` from client slot `slot`'s puppet on the host, in total (no pose pad), or a negative number when the puppet has no
// body to measure from. The reach of the dig, and of a use of a hole (coop/world/bury/bury_use_host).
float SenderDistance(uint8_t slot, const ue_wrap::FVector& at);

// Whether client slot `slot`'s shovel holds dirt as the host knows it: a shovel dig of the slot was granted since its last throw. Reading
// it spends it, since the sender's game empties its shovel after every throw (the throw's judge, coop/world/bury/bury_throw_host).
bool TakeShovelDirt(uint8_t slot);

// One admitted BuryAsk from client slot `slot` (HOST).
void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask);

// The session's end: says what this session judged, and forgets it.
void OnDisconnect();

}  // namespace coop::bury_dig_host
