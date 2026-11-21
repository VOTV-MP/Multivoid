// coop/dev/building_nail_selftest.h -- [dev] the rules of a client's nail link on stated inputs: a copy that waits on two
// end element ids links only when both have bound, stays unlinked after the give-up of one, drops its hold with its copy,
// shares one hold per end among the copies that wait on it, and replaces what it waits on when a state changes its ends.
// No live run can force a nail ahead of its ends, so this is where the hold is proven. It drives coop/building/building_nail
// and coop/element/bind_wait with synthetic ids from outside every range the registry allocates (above kMaxElements, below
// kInvalidId, clear of bind_wait_selftest's), with the link's three engine seams replaced (building_nail::selftest::Hooks).
// bind_wait is game-thread state, so the boot call posts the checks to the game thread; with real holds in the wait the
// pump would run them, so it says SKIPPED then and runs nothing. It runs once per process (boot_selftests::RunOnce's statics
// and RunOnce's own latch) and leaves no trace: building_nail's counters and bind_wait's totals and kind tallies are put back
// as they were. Like the other boot selftests it has no ini gate (bind_wait_selftest's own `bind_wait_selftest=1` key is not
// the boot switch).
// "[BUILDING-NAIL-SELFTEST] PASS" is the marker, "... FAIL" the fail marker. Not run with bind_wait_red=1, which refuses every
// hold by design: then it says so and runs nothing.

#pragma once

namespace coop::dev::building_nail_selftest {

// Posts the checks to the game thread, once per process. True when they were posted. Any thread.
bool RunOnce();

}  // namespace coop::dev::building_nail_selftest
