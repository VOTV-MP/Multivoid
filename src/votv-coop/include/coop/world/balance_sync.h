// coop/world/balance_sync.h -- shared host-authoritative credit balance (saveSlot.Points).
//
// The HOST owns the canonical balance. It watches lib_C::addPoints at the script gate -- the one
// writer in a world: shop orders, signal-disk sells, task rewards, the host's cheat points -- and
// broadcasts BalanceSync once that body has run or a world has begun with a save's points, and to
// a joining client on its connect edge, so every peer MIRRORS the host's balance. The CLIENT writes the host's absolute value directly, with
// no AddPoints side-effects -- the MTA server-economy shape. SetSession, Tick and the connect edge
// run on the net-pump game thread, and a received value is stashed for Tick to write.
//
// THE WIRE IS ONE-WAY, HOST TO CLIENT. A client-to-host BalanceDelta request lane once existed and
// the host applied it through AddPoints with NO value bound, so any peer could set the shared
// balance to plus or minus 2^31. It was retired whole rather than clamped: a clamp keeps a
// client-authored economy lane alive as a foothold and needs a "legitimate range" nobody can
// define. Its successor is OrderRequest, where the client sends list_store row names and the HOST
// prices and charges the order (coop/items/order_sync).

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::balance_sync {

void SetSession(coop::net::Session* session);

// Per-tick (net_pump game thread): on the HOST, broadcast BalanceSync if the balance is owed
// (above), retrying if no peer accepts it; on a CLIENT, retry applying the latest pending host
// balance until the saveSlot resolves (a connect-edge sync can arrive before the gamemode loads).
// No-op when not connected.
void Tick();

// HOST: send the current balance to ONE slot, right now. Two callers, one reason -- the broadcast in
// Tick() fires only when the host's balance is owed (above), so anything that needs a specific peer to
// converge while the value is STATIC has to say so directly:
//   * the connect edge, since a joiner's balance would otherwise stay wrong until the host next
//     spent or earned something;
//   * an order REFUSAL, because the host's balance does not move when it refuses, yet the client
//     has already debited itself: the laptop's order button calls `lib_C::addPoints(-price)` before
//     the order is ever forwarded, and that call is EX_LocalVirtualFunction, so it cannot be
//     suppressed. Without this send the phantom debit persists until the host's balance happens to
//     change.
// The name says the ACTION rather than one trigger, because naming a trigger is how the refusal
// path came to be designed around a second function that did the same thing.
void SendCurrentToSlot(int slot);

// RECEIVER (client): take the host's ABSOLUTE balance for saveSlot.Points; the host refuses a
// client's copy at its receive edge. The write itself is Tick's, on the game thread: this stashes
// the value, and Tick retries the write until the saveSlot resolves.
void ApplyFromHost(int32_t total);

// Drop what is owed on session teardown (a joiner is told by its connect edge).
void OnDisconnect();

}  // namespace coop::balance_sync
