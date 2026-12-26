// harness/autotest/level_visit_lamp.h -- [dev] the level-visit drill's lantern steps (level_visit_look = lamp). Private to
// the level-visit drill.

#pragma once

namespace harness::autotest {

// Face the visited map's lantern, take it in hand, light it, put it down: each step on the state the one before left.
// `holding` answers whether the player has a thing in hand; it is asked off the game thread.
void LampSequence(bool (*holding)());

}  // namespace harness::autotest
