// coop/props/vending_sync.h -- a vending machine's coins, buys, balance and stock are the host's.
//
// A vending machine (prop_vending_C, and the soda machine) keeps a balance and each item's stock in its own fields: a
// coin used on it (playerUsedOn, a `pmoney_` prop) adds to the balance and the coin goes; its action 4 buys the item
// the player looks at (`lookAtItem`), spending the balance and one of its stock, and drops it; its action 7 drops the
// balance back as coins; its stock timer restocks it. Each ran on the machine that did it, so every player's machine
// had its own balance and stock. Now:
//   CLIENT -- its coin, buy (with the item it looks at) and change go to the host (VendingAsk); its own copy runs none
//             of them, and its stock timer is refused. The coin it put in goes from its hand at once.
//   HOST   -- judges each ask (a vending machine, the sender within 4 m, three a second, a coin by its name) and runs its
//             own machine's verb, whose coins and items the prop lanes carry; it names each machine's balance and stock
//             (VendingState) when they change and to a joiner, and a client writes them and redraws the item boxes.
// Game thread.

#pragma once

namespace coop::net {
class Session;
struct VendingAskPayload;
struct VendingStatePayload;
}  // namespace coop::net

namespace coop::vending_sync {

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::VendingAskPayload& p);  // HOST
void OnState(const coop::net::VendingStatePayload& p);              // CLIENT

void OnDisconnect();

}  // namespace coop::vending_sync
