// coop/creatures/murderfur_target.h -- the murder kerfur's choice of the player it hunts, as a pure function.
//
// The host's kerfur reads player 0 for its chase, wheel, steering and stage 0 sight trace, and it is answered with one
// player's body (coop/creatures/murderfur_hunt). Which player is decided before each of its looks, one run of its
// timer_detect a second. Given whom it hunts now and how each player stands to it, the rule answers:
//   KEEP     a player it can still have (connected, alive, with a body) is kept at stage 2 whatever stands between
//            them; below it until the tenth look in a row that did not see that player. Seen again, the count restarts.
//   ACQUIRE  otherwise the nearest player seen, the earlier slot on a tie; at stage 2 the nearest at any range, since
//            the Blueprint's own chase there needs no sight.
//   NOBODY   with neither, no target: the reads stay the host's, so the Blueprint's own "nobody" branch runs.
// The rule keeps its own count and does not read the Blueprint's targetPlayer: the sight sphere takes any player's
// body, a puppet too, and starts its ten seconds anew for whoever stands near.
// Seen means within the sight range of the stage (5000 cm, 10000 from stage 1), and at stage 0 also a clear static line
// from the kerfur's arrow to the head, as the Blueprint's own stage 0 look demands. No engine, no session: any thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::murderfur_target {

inline constexpr float   kSightCm = 5000.f;        // the sight sphere's radius at stage 0
inline constexpr float   kLaterSightCm = 10000.f;  // and from stage 1
inline constexpr int     kLooksToLose = 10;        // looks in a row without sight that lose the target below stage 2
inline constexpr int     kChaseStage = 2;          // from this stage the hunt needs neither sight nor range

inline constexpr uint8_t kNoTarget = 0xFF;
inline constexpr uint8_t kHostSlot = 0;

// One connected player with a body as a look finds it: the slot, whether it counts as alive (the host always does), its
// 3D distance from the kerfur (negative when its body did not read) and, at stage 0, whether the static line from the
// arrow to its head is clear.
struct PlayerView {
    uint8_t slot;
    bool    alive;
    float   distanceCm;
    bool    clearLine;
};

// What the rule carries from look to look: the target (kNoTarget for nobody) and the looks in a row that missed it.
struct Hunt {
    uint8_t target = kNoTarget;
    uint8_t unseen = 0;
};

// Why a choice changed the target. Touched is the attack's (coop/creatures/murderfur_hunt); the rest are the rule's.
enum class Reason : uint8_t { Kept, Seen, Lost, Gone, Nearest, Touched };

struct Choice {
    Hunt   hunt;
    Reason reason;
};

// Does a look at `stage` see this player: a living player with a body, in range, and at stage 0 in a clear line.
bool Sees(const PlayerView& v, int stage);

// The hunt after one look at `stage`. `players` lists each slot at most once, in slot order; a slot absent from it is a
// player that is gone. Pure.
Choice Decide(const Hunt& now, int stage, const PlayerView* players, size_t n);

// The slot whose body answers the kerfur's reads: the target's, the host's for nobody.
inline uint8_t SlotOf(const Hunt& hunt) { return hunt.target == kNoTarget ? kHostSlot : hunt.target; }

// The rule's boot selftest: each row from a stated input. Prints `murderfur_target selftest: ALL PASS (N checks)` or,
// per failing row, `murderfur_target selftest FAIL: <what>`. True when every row passed.
bool RunSelftest();

}  // namespace coop::murderfur_target
