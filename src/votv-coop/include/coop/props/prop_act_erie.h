// coop/props/prop_act_erie.h -- a client's acts on the living Erie: an entry of prop_act's family registry
// (coop/props/prop_act_families).
//
// The living Erie is the host's (coop/creatures/erie_sync), so a client's mirror runs none of its player's verbs. A feed
// (playerUsedOn), a hit by this client's own player (addDamage) and a cut (slice) are cancelled and asked of the host,
// which runs the Erie's own body on its copy for the asker (apply HostRun). The use-menu's pick-up (actionOptionIndex 7)
// and a mirrored drag's playerTryToCollect are only cancelled, with a line: carrying the Erie off is not built.
//   FEED: the ask names the press by a number and the held item by the hash of its class and name; one feed is in flight.
//   The host judges the hand lane's own record of the sender against that hash and its one use, builds the item in the
//   puppet's hand (coop/player/hand_carry), and spends the hold only once the Erie has eaten it. The answer's byte says
//   whether it ate, and only then does the item the press pledged end. A feed it takes nothing of (it still eats, or the
//   item is no food) is granted and says nothing, as the game's own body.
//   HIT and CUT: the host runs addDamage or slice; a cut needs a knife in the sender's hand. A knife's press that cuts
//   swings too: its cut is asked and its hit is not.
// The entry registers itself; nothing names it but the wire's family byte. Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_erie {

// The op byte of the verb (verb[0]).
enum class Op : uint8_t { Feed = 1, Hit = 2, Cut = 3 };
inline constexpr int kOps = 4;   // an array indexed by an op's value

namespace dev {   // called only from src/coop/dev/ (the Erie drill); counted always, inert unless called

struct Counts {
    // CLIENT
    uint32_t asked[kOps] = {};     // asks sent, per op
    uint32_t replies[kOps] = {};   // the host's answers, per op
    bool     lastGranted = false;  // the newest answer's
    bool     lastEaten = false;    // the newest answer's: the host's Erie ate the item
    uint32_t consumed = 0;         // eaten feeds that ended the pledged item here
    uint32_t refusedCarry = 0;     // pick-ups and collects cancelled
    // HOST
    uint32_t judged[kOps] = {};    // asks that reached the family's judge, per op
    uint32_t ran[kOps] = {};       // verbs run on the host's Erie for a client (a feed: eaten), per op
    uint32_t spends = 0;           // holds spent
    uint32_t refusedHand = 0;      // an empty hand, or no knife for a cut
    uint32_t refusedHash = 0;      // the held item is not the one the feed names
    uint32_t refusedSpent = 0;     // the hold has no use left
    uint32_t untaken = 0;          // feeds the Erie's own body ran and took nothing of: no refusal
    uint32_t refusedCarried = 0;   // the item could not be built in the puppet's hand
};
const Counts& Read();

void HoldConsume(bool on);   // CLIENT: while on, an eaten feed leaves the pledged item in the hand

// CLIENT: a feed of the held item whose ask carries the hash of (cls, name) and not the item's own. False when nothing was
// sent: no session, no mirror, nothing held, or a feed already in flight.
bool ForgeFeed(void* erie, const wchar_t* cls, const wchar_t* name);

}  // namespace dev

}  // namespace coop::prop_act_erie
