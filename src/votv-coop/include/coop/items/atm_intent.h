// coop/items/atm_intent.h -- a client's ATM deposit and withdrawal, run on the host. A client's withdrawal
// (ue_wrap/devices/atm.h) took the points off its own mirror only, the host's next balance row put them back, and its bills
// were real: free points. Both verbs are asked of the host (AtmAsk, the ATM named by where it stands).
//   * WITHDRAW: the ATM's own withdraw and the screen's debit (lib_C::addPoints from ui_atm_C) are cancelled on a client. The
//     host prices the counts with its own screen and balance, takes the price and runs the ATM's withdraw: its bills are the
//     host's props. A client's puppet pockets none (its game mode is null), so they stand by the ATM for the taking.
//   * DEPOSIT: agree, destroy, pay. A listed bill used on an ATM is asked and stays in hand. The host notes its own record of
//     the asker's hand as the ask arrives, judges that bill (its hold unspent, coop/player/hand_spend) and only agrees. The
//     asker destroys the pledged bill if its hand still holds it (coop/player/hand_carry) and says which (AtmAsk Spent). On a
//     destroyed bill the host charges the hold and runs the ATM's playerUsedOn for the asker's puppet; where the ATM or the
//     body is gone, or the balance did not rise, it credits the agreed price. One grant is open per asker: its next deposit
//     waits for the word. A grant ends by the word, the asker's leave, the session's end or a new world.
//
// The judge runs per asker from a bounded queue: its world ready, its player alive, the ATM in reach; an ask of a world not
// yet ready waits. A refusal is counted by reason and answered with the balance, or a deposit's refusal. A guest who leaves
// between destroying its bill and the host hearing of it loses that bill's points. Join: nothing to seed; the balance is
// balance_sync's, the bills are props and a grant is one round trip long. Host alone: nothing is asked. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct AtmAskPayload;
struct AtmAnswerPayload;
}  // namespace coop::net

namespace coop::atm_intent {

// The three watches are registered at the first call.
void Install(coop::net::Session* session);

// Per frame, on the host: each asker's queue served.
void Tick(coop::net::Session& session);

// HOST: a client's ask, its fields checked and queued; its word on a grant taken at once.
void OnAsk(coop::net::Session& session, const coop::net::AtmAskPayload& p, uint8_t senderSlot);

// CLIENT: the host's answer to a deposit of this peer's. Every agreement is met with a word.
void OnAnswer(const coop::net::AtmAnswerPayload& p);

void OnDisconnect();

// What this peer did this session, for the drill.
struct Counts {
    // CLIENT
    uint32_t withdrawsAsked = 0;   // a withdrawal's counts sent, its own withdraw cancelled
    uint32_t depositsAsked = 0;    // a held bill asked
    uint32_t billsSpent = 0;       // a held bill destroyed on the host's agreement
    uint32_t depositsRefused = 0;  // a deposit the host refused
    uint32_t strayGrants = 0;      // an agreement for no bill asked, answered "not destroyed"
    uint32_t strayRefusals = 0;    // a refusal for no bill asked
    uint32_t debitsCancelled = 0;  // the ATM screen's own debit, cancelled here (the host takes the price)
    // HOST
    uint32_t withdrawsRun = 0;     // a withdrawal run for a client
    int32_t withdrawnPoints = 0;   // the points those took off
    uint32_t granted = 0;          // a deposit agreed
    uint32_t depositsPaid = 0;     // a destroyed bill paid
    int32_t depositedPoints = 0;   // the points those added
    uint32_t refused = 0;          // an ask refused, or ended unpaid
    // EITHER
    uint32_t keptBills = 0;        // an agreement whose bill was not destroyed: said (client), heard (host)
};
Counts Read();

}  // namespace coop::atm_intent
