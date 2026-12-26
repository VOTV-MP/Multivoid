// harness/autotest/level_visit_storm.h -- [dev] the level-visit drill's storm checks: which player the host's lightning roll
// is thrown around while one of them is in a visited map (coop/world/storm_target). Private to the level-visit drill.

#pragma once

#include <string>

namespace harness::autotest {

// Who a storm check expects to be picked.
enum class StormPick { Host, Guest, Nobody };

// HOST: asks the pick many times. 1 when it named only `want` (`why` says so), 0 when it named another (`why` names who).
// The guest is any slot but the host's.
int JudgeStormPick(StormPick want, std::string& why);

// HOST: one roll of the church's with its chance made sure.
struct StormRoll {
    bool called = false;     // the church stands and its roll was called
    bool cancelled = false;  // the roll was refused because nobody is in the world
    bool bore = false;       // a lightning analyzer was born; a roll that ran bears none where its point has no ground under it
};
StormRoll RollStorm();

}  // namespace harness::autotest
