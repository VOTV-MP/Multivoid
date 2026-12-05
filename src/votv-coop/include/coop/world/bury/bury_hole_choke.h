// coop/world/bury/bury_hole_choke.h -- on a client, the game mints no hole after its world is ready.
//
// A hole's BeginPlay IS its reveal: it overlaps a mound, mints the loot, and ends the mound. A client's own game makes holes (a
// shovel's dig, a rake's, a zombie's or funguy's landing, a goreSlither) and each would reveal a mound of its own copies: loot the
// host never sent. So one script-gate row on dirthole_C::ReceiveBeginPlay refuses the reveal on a client, armed per object by
// net_pump::IsInAnnouncedWorld (false until this client's world is announced, and again at a world change: before it, every hole
// is the save's own load and runs). The rake's own BeginPlay calls this one and then swaps its mesh, so the one row is the rake's
// too. What it does with the hole depends on what the hole is:
//   a copy the lane makes (an open bury_apply_latch): the reveal is cancelled, the actor kept: the host's hole is the one that revealed.
//   a susDirtHole's child (a ChildActorComponent's actor, or one whose owner cannot be read): cancelled, the actor kept. The fixture
//     lane owns that hole, and its reveal is the host's.
//   anything else: cancelled, and the actor destroyed at the next tick. When the local player's dig is open, the hole is the dig:
//     it is asked of the host first (coop/world/bury/bury_dig_client).
// Gameplay layer (principle 7); game thread. The divergence from MTA is written at coop/world/bury/bury_choke.h.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_hole_choke {

// Stores the session pointer and, on a client, registers the watch (it goes live once the game thread resolves its name); on a host
// it is not registered, and is retired if an earlier client session left it. Idempotent: the pump calls it every tick, from the load
// window on, and it resets no count and no queue.
void Install(coop::net::Session* session);

// The session's end: says the refused counts, and forgets them, the said-latches and the holes awaiting a destroy.
void OnDisconnect();

// Every net-pump tick: destroys the holes a cancelled BeginPlay left.
void Tick();

}  // namespace coop::bury_hole_choke
