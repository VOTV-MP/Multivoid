// coop/props/prop_act_vending.h -- a vending machine's coin, buy and change, as a family of prop_act
// (coop/props/prop_act_families): the host's.
//
// A vending machine (prop_vending_C, and the soda machine below it) keeps a balance and each item's stock in its own fields. A
// coin used on it adds to the balance, action 4 buys the item the player looks at, action 7 drops the balance back as coins. A
// client's use of any of them on a shared machine is cancelled where it enters and asked of the host (the Vending family: one
// request, the op in the first byte of its verb), which judges the sender's reach, the machine's own conditions and, for a coin,
// the hand lane's record of the sender's hand, and runs the machine's own body on its copy inside the asker's feedback scope. The
// machine's balance and stock are the family's state kind (coop/props/prop_act_state): told to every client where the game changes
// them (the machine's ubergraph, but for its tick entry, and its loadData), and to a joiner in the state snapshot. A coin stays in
// the asker's hand until the host answers: the family's reply hook destroys the asked coin on a grant and leaves it on a refusal,
// a late answer included. A client's own save record of a machine is refused by a record gate (vending_record_gate.cpp), so a
// client never sets a machine's prices or items, and the balance and stock the record also carries are owned by the state kind.
// A coin runs only when the host counts a money item of that name for the asker (coop/items/money_counts), and leaves the
// count when the balance rose. Game thread.
#pragma once

#include "coop/net/protocol.h"

#include <cstdint>
#include <string>

namespace coop::prop_act_vending {

// The wire kind of the machine's state (chest 1, hive 2, switch 3, churn 4 and 5).
inline constexpr uint8_t kStateKind = 6;
// The state's most items; both machines the game ships hold seven.
inline constexpr uint8_t kMaxItems = 32;

// Per frame: a machine class that was not loaded at the install is declared the state kind's once the object index lists it.
void Tick();

// What this peer has done this session, which the [dev] vending drill reads for its events. A read.
struct Counts {
    // HOST
    uint32_t ran = 0;              // a buy or change run for a client
    uint32_t refused = 0;          // an ask refused: the judge's, a coin the host counts none of, or one the verb gave nothing for
    uint32_t uncounted = 0;        // of those, a coin of a name the host counts none of for the asker: the verb did not run
    uint32_t noRise = 0;           // of those, a coin the machine's own verb gave no balance for
    uint32_t granted = 0;          // a coin that raised the balance
    uint32_t grantsWithheld = 0;   // the red: a raised balance answered as refused
    uint32_t recordsRefused = 0;   // a client's save record of a machine refused by the record gate
    uint32_t recordsTaken = 0;     // the red: a client's record let through
    // CLIENT
    uint32_t asked = 0;            // an ask sent
    uint32_t applied = 0;          // a state written onto a copy
    uint32_t answered = 0;         // the host's answers to this client's asks, granted or refused
    uint32_t grantsApplied = 0;    // a coin's grant taken
    uint32_t refusalsHeard = 0;    // an ask the host refused
    uint32_t coinsSpent = 0;       // an asked coin destroyed on a grant
    uint32_t grantsNoCoin = 0;     // a grant that found no coin of this peer to destroy
    uint32_t stocksRefused = 0;    // the copy's own restock timer, cancelled
    bool lastGranted = false;      // the last answer was a grant
    int32_t lastBalance = -1;      // the balance of the last state applied
    int32_t lastGrantBalance = -1; // the copy's balance when the last coin's grant was taken
};
Counts Read();

// CLIENT: how many times this machine copy's own loadData ran here and the balance the last run restored. False when it never did.
bool LoadOf(void* machine, uint32_t& runs, int32_t& lastBalance);

namespace dev {
// HOST, the drill's fixture seam: a machine whose fields the drill wrote is told to every client as the game's own change would
// have been. False off the host, or for no machine.
bool PublishNow(void* machine);
}  // namespace dev

namespace internal {   // pure, no engine call: prop_act_selftest drives it
inline constexpr uint8_t kOpCoin = 1, kOpBuy = 2, kOpChange = 3;   // the verb's first byte
// The verb of an ask as the client builds it: the op, then a coin's number of its own (bytes 1..4) or a buy's item name (from byte 1),
// the rest zero. And whether the host's judge takes a verb's shape.
void MakeVerb(uint8_t op, const std::wstring& name, uint32_t nonce, char (&verb)[coop::net::kPropActVerbBytes]);
bool VerbFits(const char (&verb)[coop::net::kPropActVerbBytes]);
}  // namespace internal

namespace detail {   // what the family and its record gate (vending_record_gate.cpp) share
void RegisterRecordGate();
void ForgetRecordGate();   // the session ended: what the gate said once is said again
Counts& Mutable();
}  // namespace detail

}  // namespace coop::prop_act_vending
