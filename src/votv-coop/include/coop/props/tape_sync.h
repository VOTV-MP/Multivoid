// coop/props/tape_sync.h -- a tape's repair of a prop is the host's.
//
// The office tape (prop_officetape_C), in a player's hand, follows its holder's look to a prop (its tick sets `prop`), and
// its left click sets that prop's health (its comp_physicsImpact_C `health`) back to its full (`damageData.health`),
// takes one of its own `uses`, plays its `audio` and goes at none; on a prop at full it says the object is fine. A prop's
// health is the host's (a client never decides a prop's damage: coop/props/prop_damage_gate). The tape in a hand is no
// world prop and has no element id (coop/player/hand_item): its uses are its holder's, as the game keeps them on that
// actor alone (the tape saves no record). On the TapeAsk and TapeState kinds:
//   CLIENT -- its click on a prop the host names is cancelled and asked of the host (the prop and the ask's number).
//   HOST   -- judges it per sender (alive, a tape in its hand, the prop within its reach, its queue's budget), mends its
//             prop or finds it at full, and sends the result: a repair to every client, the prop's health and the
//             repairer; a refusal or a prop at full to the asker alone, with the host's health of the prop.
//   CLIENT -- the asker's answer runs its tape's own click on its copy, the prop's copy set to what the host found, so
//             the hint, the sound, the use and, at the last, the tape's going are its hand's own; another client's copy
//             of the prop takes the host's health, and the repairer's tape in its hand sounds there.

#pragma once

// The host's own repair runs as the game's and its result goes to every client the same way. A click with no prop in
// view runs as the game's ("No prop"). A joiner is sent nothing: the tape in a hand is its holder's, and no lane carries a
// prop's health at the join. Game thread.

#include <cstdint>

namespace coop::net {
class Session;
struct TapeAskPayload;
struct TapeStatePayload;
}  // namespace coop::net

namespace coop::tape_sync {

void Install(coop::net::Session* session);

// Settles the watch and serves the host's queues.
void Tick();

void OnAsk(int senderSlot, const coop::net::TapeAskPayload& p);  // HOST
void OnState(const coop::net::TapeStatePayload& p);              // CLIENT

void OnDisconnect();

// The lane's counts, for its drill (coop/dev/photo_tape_drill). Game thread.
namespace dev {
struct Counts {
    uint32_t asked = 0, ranLocal = 0;                  // CLIENT: clicks asked; clicks run unasked (the red)
    uint32_t answered = 0, mendedHere = 0;             // CLIENT: answers to its asks; repairs it took (any repairer)
    uint32_t mended = 0, fine = 0, refused = 0;        // HOST: the judged asks' ends
    uint32_t ownMended = 0;                            // HOST: its own player's repairs sent on
    uint8_t lastWhy = 0xFF;                            // HOST: the last refusal's reason (Why's number)
    uint32_t lastRefusedProp = 0;
};
Counts Read();
// The reason numbers a drill reads in lastWhy.
inline constexpr uint8_t kWhyNotHeld = 3, kWhyOutOfReach = 5;
}  // namespace dev

}  // namespace coop::tape_sync
