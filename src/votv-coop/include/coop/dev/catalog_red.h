// coop/dev/catalog_red.h -- [dev] what the drill of the model catalog (row catalog_drill) breaks, as the code it breaks
// reads it, and the drill's one ask of that code. Read once per process; with the row off an ask costs one test.
// Honoured only in a process the test rig started, which carries the run's epoch.
//
// The catalog's core asks these:
//   Open()          takes TakeStale(): once true, the list is asked though its day is today.
//   the list fetch  with SplitSet, each of the three lists is taken on its own.
//   Download()      with NoAdult, the entry's adult mark is not read.
//   Close()         with LostJob, every model job is cancelled.

#pragma once

#include <cstdint>

namespace coop::dev::catalog_red {

enum class Arm : uint8_t {
    None,
    SplitSet,  // the lists are taken one by one
    NoAdult,   // an adult entry makes a skin with no adult mark
    LostJob,   // a download is dropped with the page
};

bool Is(Arm arm);

// The drill's: the next TakeStale() answers true.
void ForceStale();
bool TakeStale();

}  // namespace coop::dev::catalog_red
