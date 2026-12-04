// coop/props/vending_sync.h -- a vending machine's coins, buys, balance and stock are the host's.
// A vending machine (prop_vending_C, and the soda machine) keeps a balance and each item's stock in its own fields, and its
// coin, buy and change ran on the machine of the player who did them. Now:
//   CLIENT -- its coin, buy (with the item it looks at) and change are cancelled and asked of the host (VendingAsk); its
//             stock timer is refused. A coin stays in the asker's hand until the host answers: the grant (VendingState
//             granted = 1) destroys the asked coin wherever it is, a refusal (granted = 2) leaves it. A state for a copy not
//             bound yet is held and applied at its bind.
//   HOST   -- judges each ask (a machine, the sender within 4 m, three a second, a coin by the hand lane's own record, a
//             buy's item in the list) and runs its machine's verb inside the asker's feedback scope. It reads the balance
//             and stock where the game changes them (the ubergraph, except its tick entry, and loadData) and names them to
//             every client when they differ from what they were told; a joiner's machine state comes with its record (the prop
//             record lane), and a client's own record of a machine is refused by a record gate and answered with the host's row.
// The coin is judged at the level of a prop in a player's hand (its holder's own, coop/props/mirror_gate.h:3-4): this lane is
// not money-safe (vending_sync.cpp).
// Game thread.

#pragma once

#include <cstdint>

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


// CLIENT (coop/props/remote_prop): a prop copy was bound to element id `eid`; a state held for it is applied.
void OnBound(uint32_t eid, void* actor);

// CLIENT: the world changed under the session: the states held and the coins asked go.
void OnClientWorldReady();

void OnDisconnect();

// What this peer has done this session, for the [dev] vending drill's events. A read.
struct Counts {
    // HOST
    uint32_t taken = 0;           // a buy or change run for a client
    uint32_t refused = 0;         // an ask refused, a coin that raised no balance included
    uint32_t noRise = 0;          // of those, a coin the machine's own verb gave no balance for
    uint32_t granted = 0;         // a coin that raised the balance
    uint32_t grantsWithheld = 0;  // the red: a raised balance with no grant sent
    uint32_t statesSent = 0;      // a change told to every client
    uint32_t statesWithheld = 0;  // the red: a change not told
    // CLIENT
    uint32_t asked = 0;
    uint32_t applied = 0;         // a state written onto a copy
    uint32_t grantsApplied = 0;
    uint32_t refusalsHeard = 0;
    uint32_t coinsSpent = 0;      // an asked coin destroyed on a grant
    uint32_t grantsNoCoin = 0;    // a grant that found no coin of this peer to destroy
    uint32_t stocksRefused = 0;
    uint32_t recordsRefused = 0;   // HOST: a client's save record of a machine refused by the record gate
    uint32_t recordsTaken = 0;     // HOST, the red: a client's record let through
    int32_t lastBalance = -1;       // the balance of the last state applied
    int32_t lastGrantBalance = -1;  // the balance of the last grant applied
};
Counts Read();

// CLIENT: how many times this machine copy's own loadData ran here and the balance the last run restored. False when it never did.
bool LoadOf(void* machine, uint32_t& runs, int32_t& lastBalance);

namespace dev {
// HOST, the drill's fixture seam: a machine whose fields the drill wrote is named to every client as the game's own change
// would have been. False when this is not the host or `machine` is none.
bool PublishNow(void* machine);
}  // namespace dev

}  // namespace coop::vending_sync
