// coop/items/atm_intent.h -- a client's ATM deposit and withdrawal, run on the host. A client's withdrawal
// (ue_wrap/devices/atm.h) took the points off its own mirror only, the host's next balance row put them back, and its
// bills were real: free points. Both verbs are the host's (an AtmAsk, the ATM named by where it stands).
//   * WITHDRAW: the ATM's own withdraw is cancelled on a client, so its copy is never busy and spawns no bill, and its
//     `list` (the screen's counts) is asked. The screen's own debit on the client is cancelled (lib_C::addPoints from
//     ui_atm_C). The host prices the counts with its own screen against its own
//     balance, takes the price and runs the ATM's withdraw; the bills reach every peer as the host's props.
//   * DEPOSIT: a client's playerUsedOn at an ATM with a listed bill in hand is cancelled and asked. The host reads the
//     bill from its record of the asker's hand, runs the ATM's own playerUsedOn for the asker's puppet and grants only
//     when its balance rose; the bill stays in hand until then, and the grant is hand_carry's consumed word on the
//     bill's pledge (destroyed only while the hand still holds it).
// The host's judge runs per asker from a bounded queue: the asker's world is ready, its player alive, the ATM in reach.
// A refusal is counted by reason and answered with the host's state (the balance, or a deposit's refusal). NOT
// money-safe against a modified client, like the vending coin (coop/props/prop_act_vending.h). Join: nothing at the cut;
// the balance is balance_sync's and the bills are props. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct AtmAskPayload;
struct AtmAnswerPayload;
}  // namespace coop::net

namespace coop::atm_intent {

void Install(coop::net::Session* session);

// Per frame: the three watches settled, and on the host each asker's queue served.
void Tick(coop::net::Session& session);

// HOST: a client's ask, its fields checked and queued.
void OnAsk(coop::net::Session& session, const coop::net::AtmAskPayload& p, uint8_t senderSlot);

// CLIENT: the host's answer to a deposit of this peer's.
void OnAnswer(const coop::net::AtmAnswerPayload& p);

void OnDisconnect();

// What this peer did this session, for the drill.
struct Counts {
    // CLIENT
    uint32_t withdrawsAsked = 0;   // a withdrawal's counts sent, its own withdraw cancelled
    uint32_t depositsAsked = 0;    // a held bill asked
    uint32_t billsSpent = 0;       // a held bill destroyed on the host's grant
    uint32_t depositsRefused = 0;  // a deposit the host refused
    uint32_t debitsCancelled = 0;  // the ATM screen's own debit, cancelled here (the host takes the price)
    // HOST
    uint32_t withdrawsRun = 0;     // a withdrawal run for a client
    int32_t withdrawnPoints = 0;   // the points those took off
    uint32_t depositsPaid = 0;     // a deposit that raised the balance
    int32_t depositedPoints = 0;   // the points those added
    uint32_t refused = 0;          // an ask refused
};
Counts Read();

}  // namespace coop::atm_intent
