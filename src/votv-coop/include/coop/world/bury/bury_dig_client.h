// coop/world/bury/bury_dig_client.h -- a client's dig is an ask of the host. The client's own game makes a hole when its player's
// shovel or rake digs, and the hole's BeginPlay is a reveal the lane refuses on a client (coop/world/bury/bury_hole_choke). So the
// lane tells that hole from the others (a zombie's or a funguy's landing, a goreSlither) by a one-frame latch the player's own dig opens:
//   the shovel: mainPlayer_C's OnNotifyBegin of the dig montage, the notify named "dig", on the local player;
//   the rake: prop_rake_C's OnNotifyBegin of its use, the notify named "clean", on the rake the local player holds.
// Each watch only SETS the latch and never cancels: the same notify body also scoops a trash pile and digs out a murder kerfuro. The hole
// the body makes is made inside the call, so the latch is open at that hole's BeginPlay; the choke then reads the hole itself (class,
// place, matType) and sends BuryAsk Dig under a request id. A hole made outside the latch is no ask.
// The host's refusal comes back as BuryAnswer, and the client says the reason's fixed text on its own HUD. Gameplay layer (principle 7);
// game thread.

#pragma once

#include "coop/net/protocol.h"
#include "coop/world/bury/bury_wire.h"

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_dig_client {

// Stores the session pointer and, on a client, registers the two watches (each goes live once the game thread resolves its name); on a
// host they are retired if an earlier client session left them. Idempotent: the pump calls it every tick.
void Install(coop::net::Session* session);

// Every net-pump tick: ends a latch that no POST closed (the latch is one frame), and makes the names the watches compare.
void Tick();

// The session's end: says the counts, and forgets them and the open requests.
void OnDisconnect();

// A hole this client's own game made, at its BeginPlay and before the choke destroys it (CLIENT, game thread): asked of the host when
// the local player's dig is open. True when the hole is a dig (the ask was made, sent or not), false when it is not or does not read.
bool OnClientHole(void* hole);

// One admitted BuryAnswer (CLIENT): an ask of this client that the host refused; the reason's fixed text is shown. An answer naming a
// request this client has no record of is dropped and counted.
void OnAnswer(const coop::bury_wire::Answer& answer);

// The number of the ask about to be sent, from 1 and per session: one space for every ask of this client (a dig, a use, a fill), so an
// answer names one request whichever lane sent it. The reason's fixed text, shown on the local player's HUD (an answer of another lane
// says it through here).
uint32_t NextRequestId();
void SayReason(uint8_t reason);

// DEV-DRILL ONLY (the hostile drill, coop/dev/hostile_drill_bury), game thread: an ask sent as the lane sends a dig's, its request id
// recorded, which the answer then finds (the id, or 0 when the link refused it); and a hook told of each admitted answer, before the
// lane shows its text.
uint32_t SendAsk(coop::net::BuryDigAskPayload& ask);
using AnswerHook = void (*)(uint32_t requestId, uint8_t reason);
void SetAnswerHook(AnswerHook hook);

}  // namespace coop::bury_dig_client
