// coop/items/atm_intent.h -- a client's ATM use, run on the host. A client's own withdrawal (ue_wrap/devices/atm.h) took
// the points off its mirror only, the host's next balance row put them back, and its bills were real: free points. Both
// verbs are asked of the host (AtmAsk, the ATM named by where it stands).
//   * WITHDRAW: the ATM's withdraw and the screen's debit (lib_C::addPoints from ui_atm_C) are cancelled on a client; the
//     host prices with its own screen and balance and runs the ATM's withdraw; the ATM throws the bills out in front of it.
//     Its hints go to the asker, the late "ATM finished" included, as does the refusal sound of an ask the host judged.
//   * DEPOSIT: agree, destroy, pay. A listed bill used on an ATM stays in hand. The host judges the bill its record of the
//     asker's hand held as the ask arrived (hold unspent, coop/player/hand_spend; a bill it counts for the asker,
//     coop/items/money_counts) and only agrees, reserving the counted unit; the asker destroys it if its hand still holds it
//     (coop/player/hand_carry) and says which (AtmAsk Spent). Then the host takes the unit, charges the hold and runs the
//     ATM's playerUsedOn for the puppet, crediting the agreed price where that pays nothing. A bill kept gives the unit
//     back. One grant per asker; it ends by the word, the asker's leave, the session's end or a new world.
// Asks are judged from a bounded queue per asker: world ready (else they wait), player alive, ATM in reach. A refusal is
// counted and answered. A guest who leaves between destroying its bill and the host hearing of it loses its points, and the
// host's count then holds that bill.
// Join: nothing to seed. Host alone: nothing is asked. Game thread.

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

// Per frame: on the host each asker's queue served, on a client a word a send refused sent again.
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
    uint32_t paidByAtm = 0;        // of those, the ATM's own deposit paid, not the agreed price in its place
    int32_t depositedPoints = 0;   // the points those added
    uint32_t refused = 0;          // an ask refused, or ended unpaid
    uint32_t refusedBusy = 0;      // of those, the ATM was busy
    uint32_t refusedShort = 0;     // of those, the balance was short
    uint32_t refusedList = 0;      // of those, the bill list was not the host's
    uint32_t refusedUncounted = 0; // of those, the host counted no such bill for the asker
    // EITHER
    uint32_t keptBills = 0;        // an agreement whose bill was not destroyed: said (client), heard (host)
};
Counts Read();

}  // namespace coop::atm_intent
