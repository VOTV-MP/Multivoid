// coop/creatures/murderfur_target_selftest.cpp -- the kerfur's target rule on stated inputs
// (coop/creatures/murderfur_target.h).
//
// A run shows the rule only through the looks its players happen to give it: a wrong count or a wrong tie reads as a
// kerfur that hunts someone. Each row names its players, its stage and what the kerfur must do.

#include "coop/creatures/murderfur_target.h"

#include "ue_wrap/core/log.h"

#include <cstddef>
#include <cstdint>

namespace coop::murderfur_target {
namespace {

constexpr uint8_t H = kHostSlot;
constexpr uint8_t N = kNoTarget;

// `looks` looks in a row at the same players, the hunt carried through them.
Hunt After(Hunt hunt, int looks, int stage, const PlayerView* players, size_t n) {
    for (int i = 0; i < looks; ++i) hunt = Decide(hunt, stage, players, n).hunt;
    return hunt;
}

}  // namespace

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("murderfur_target selftest FAIL: %s", what);
    };
    auto is = [](const Choice& c, uint8_t target, Reason why) { return c.hunt.target == target && c.reason == why; };

    // Seen: the range of the stage, and at stage 0 the clear line.
    check(Sees({1, true, kSightCm, true}, 0), "a player at the sight range in a clear line is seen at stage 0");
    check(!Sees({1, true, kSightCm + 1.f, true}, 0), "a player beyond 5000 cm is not seen at stage 0");
    check(Sees({1, true, kSightCm + 1.f, false}, 1), "from stage 1 the range is 10000 cm and no line is asked");
    check(!Sees({1, true, kLaterSightCm + 1.f, true}, 1), "a player beyond 10000 cm is not seen from stage 1");
    check(!Sees({1, true, 100.f, false}, 0), "a wall between them hides the player at stage 0");
    check(!Sees({1, false, 100.f, true}, 0), "a player that is not alive is not seen");
    check(!Sees({1, true, -1.f, true}, 0), "a player whose body did not read is not seen");

    // ACQUIRE: the nearest one seen, the earlier slot on a tie.
    {
        const PlayerView p[3] = {{0, true, 4000.f, true}, {1, true, 1200.f, true}, {2, true, 2000.f, true}};
        check(is(Decide(Hunt{}, 0, p, 3), 1, Reason::Seen), "with nobody the nearest seen player is taken");
    }
    {
        const PlayerView p[3] = {{0, true, 6000.f, true}, {1, true, 300.f, false}, {2, true, 4000.f, true}};
        check(is(Decide(Hunt{}, 0, p, 3), 2, Reason::Seen), "a nearer player behind a wall is passed over at stage 0");
    }
    {
        const PlayerView p[2] = {{0, true, 3000.f, true}, {1, true, 3000.f, true}};
        check(is(Decide(Hunt{}, 0, p, 2), H, Reason::Seen), "on a tie the earlier slot is taken");
    }
    // NOBODY: the host's reads stand, and a later look takes whoever it sees at once.
    {
        const PlayerView p[2] = {{0, true, 6000.f, true}, {1, true, 7000.f, true}};
        const Choice c = Decide(Hunt{}, 0, p, 2);
        check(is(c, N, Reason::Kept) && SlotOf(c.hunt) == H, "nobody seen below stage 2 gives the host");
    }
    {
        const PlayerView p[2] = {{0, true, 6000.f, true}, {1, true, 1200.f, true}};
        check(is(Decide(Hunt{}, 0, p, 2), 1, Reason::Seen), "a player seen after a look with nobody is taken at once");
    }
    check(is(Decide(Hunt{}, 0, nullptr, 0), N, Reason::Kept), "with no players listed there is nobody");

    // KEEP: a nearer player does not take it over.
    {
        const PlayerView p[2] = {{0, true, 500.f, true}, {1, true, 4000.f, true}};
        check(is(Decide(Hunt{1, 0}, 0, p, 2), 1, Reason::Kept), "a seen target stays while another stands nearer");
    }
    // The count below stage 2: nine unseen looks keep, the tenth drops, sight restarts it.
    {
        const PlayerView p[2] = {{0, true, 9000.f, true}, {1, true, 800.f, false}};
        const Hunt nine = After(Hunt{1, 0}, 9, 0, p, 2);
        check(nine.target == 1 && nine.unseen == 9, "nine unseen looks keep the target");
        check(is(Decide(nine, 0, p, 2), N, Reason::Lost), "the tenth unseen look drops the target, nobody else seen");
    }
    {
        const PlayerView p[2] = {{0, true, 900.f, true}, {1, true, 800.f, false}};
        const Hunt nine = After(Hunt{1, 0}, 9, 0, p, 2);
        check(is(Decide(nine, 0, p, 2), H, Reason::Lost), "the tenth unseen look gives the target to a seen player");
    }
    {
        const PlayerView hidden[1] = {{1, true, 800.f, false}};
        const PlayerView seen[1] = {{1, true, 800.f, true}};
        const Hunt again = Decide(After(Hunt{1, 0}, 9, 0, hidden, 1), 0, seen, 1).hunt;
        check(again.target == 1 && again.unseen == 0, "a target seen again restarts the count");
        check(After(again, 9, 0, hidden, 1).target == 1, "and nine more unseen looks keep it");
    }
    // Stage 2: kept out of sight and out of range, acquired at any range.
    {
        const PlayerView p[2] = {{0, true, 100.f, true}, {1, true, 30000.f, false}};
        check(After(Hunt{1, 0}, 40, 2, p, 2).target == 1, "at stage 2 a target out of sight is kept");
    }
    {
        const PlayerView p[2] = {{0, true, 40000.f, false}, {1, true, 30000.f, false}};
        check(is(Decide(Hunt{}, 2, p, 2), 1, Reason::Nearest), "at stage 2 the nearest player is taken at any range");
    }
    // The current one dead or gone.
    {
        const PlayerView p[2] = {{0, true, 900.f, true}, {1, false, 100.f, true}};
        check(is(Decide(Hunt{1, 0}, 0, p, 2), H, Reason::Gone), "a target that is not alive is dropped at once");
    }
    {
        const PlayerView p[2] = {{0, true, 900.f, true}, {2, true, 700.f, true}};
        check(is(Decide(Hunt{1, 0}, 0, p, 2), 2, Reason::Gone), "a target no longer listed is dropped at once");
    }
    {
        const PlayerView p[2] = {{0, true, 40000.f, false}, {1, false, 100.f, true}};
        check(is(Decide(Hunt{1, 0}, 2, p, 2), H, Reason::Gone), "at stage 2 a dead target gives the nearest anywhere");
    }
    {
        const PlayerView p[1] = {{1, false, 100.f, true}};
        check(is(Decide(Hunt{1, 0}, 0, p, 1), N, Reason::Gone), "a dead target with nobody else gives nobody");
    }

    if (pass == total) {
        UE_LOGI("murderfur_target selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("murderfur_target selftest FAIL: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace coop::murderfur_target
