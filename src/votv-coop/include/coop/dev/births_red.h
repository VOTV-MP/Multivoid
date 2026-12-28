// coop/dev/births_red.h -- [dev] the red arms of the creature births drill (the births_red row), read by the product code
// they break. Read once, and honoured only in a process the test rig started, which carries the run's epoch: a player's
// ini line alone breaks nothing.
//   guest  a guest's game bears every creature of its own: the refusal lets all births through.
//   host   a creature born while a drill step's body runs is not enrolled.
//   load   the save load is not told apart, so a guest's own save load is refused its creatures.
//   table  of the table of one player's own births only the creatures' rows are read.
//   brings a guest's save load bears the classes the host's snapshot brings (the Eries, the basalt pillars,
//          the Firetank).
//   tv     a guest runs a TV spawner's begin play (read by coop/world/spawn_authority).

#pragma once

namespace coop::dev::births_red {

bool GuestBears();  // red `guest`
bool LoadStruck();  // red `load`
bool TableStruck();  // red `table`
bool BringsStruck();  // red `brings`

// Red `host`, and a step's body runs: the birth is left out. Game thread.
bool HostLeavesOut();

// Held by the drill around a step's body on the host. Game thread.
class InStep {
public:
    InStep();
    ~InStep();
    InStep(const InStep&) = delete;
    InStep& operator=(const InStep&) = delete;
};

}  // namespace coop::dev::births_red
