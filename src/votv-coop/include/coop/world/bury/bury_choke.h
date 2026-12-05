// coop/world/bury/bury_choke.h -- on a client, the game mints no mound after its world is ready.
//
// A client's own game rolls mounds (undergroundGarbageSpawner_C::timer, about 56 a minute) and ages and ends them
// (dirthole_item_C's tick), and a mound the host holds is the host's alone (coop/world/bury). So four script-gate rows refuse
// them on a client, each armed per object by net_pump::IsInAnnouncedWorld, which is false until this client's world is announced
// and again at a world change: before it, every mint is the save's own load and runs, kept for the host's drain to bind.
//   dirthole_item_C::ReceiveBeginPlay (the 3am and goreSlither mounds inherit it): a copy the lane itself makes (an open
//     bury_apply_latch) runs; any other is cancelled and its actor destroyed at the next tick.
//   dirthole_item_C::ReceiveTick and dirthole_item_goreSlither_C::ReceiveTick (its own override): cancelled, always.
//   undergroundGarbageSpawner_C::timer: cancelled.
// Divergence from MTA: its server creates an element and sends it (reference/mtasa-blue/Server/mods/deathmatch/logic/
// CStaticFunctionDefinitions.cpp:8328); an element a client creates for itself is never shared
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:4041). Here the game's own client mints are
// refused instead of kept local, because they would diverge the loot. The rule's shape is coop/world/spawn_authority.
// Gameplay layer (principle 7); game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_choke {

// Stores the session pointer and, on a client, registers the four watches (each goes live once the game thread resolves its
// names); on a host they are not registered, and are retired if an earlier client session left them. Idempotent: the pump calls it
// every tick, from the load window on, and it resets no count and no queue.
void Install(coop::net::Session* session);

// The session's end: says the refused counts, and forgets them, the said-latches and the copies awaiting a destroy.
void OnDisconnect();

// Every net-pump tick: resolves the watches' names until they settle, and destroys the copies a cancelled BeginPlay left.
void Tick();

}  // namespace coop::bury_choke
