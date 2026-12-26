// coop/props/prop_act_erie.h -- a client's feed and cut of the living Erie: an entry of prop_act's family registry.
//
// The Erie is the host's creature, so a client's copy runs none of its player's verbs. A feed (playerUsedOn) and a cut
// (slice) are cancelled and asked of the host, which runs the Erie's own body on its copy for the asker. The use-menu's
// pick-up and a mirrored drag's collect are refused with a line. A hit is the hit lane's (coop/player/hit_intent).
//   FEED: the ask names the press by a number and the held item by its hash; one feed is in flight. The host judges the
//   hand lane's record of the sender, builds the item in the puppet's hand, and spends the hold only once the Erie ate it,
//   and only then does the pledged item end. A feed it takes nothing of is granted and says nothing, as in the game. While
//   the body runs, the Erie's reads of player 0 answer the asker's puppet, so it turns to whoever fed it.
//   CUT: it needs a knife in the sender's hand. A knife's press swings too, and that swing's hit is not sent.
// The entry registers itself; nothing names it but the wire's family byte. Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_erie {

// The op byte of the verb (verb[0]).
enum class Op : uint8_t { Feed = 1, Cut = 2 };
inline constexpr int kOps = 3;   // an array indexed by an op's value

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
