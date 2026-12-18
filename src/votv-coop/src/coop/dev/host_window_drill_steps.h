// coop/dev/host_window_drill_steps.h -- the names of the hosting window drill's presses and steps: the private half of
// coop/dev/host_window_drill (co-located, not in include/), split from it for size. The two enums the drill's state machine
// runs on and the words a verdict uses for them; it holds no state and says nothing. Game thread.

#pragma once

#include <string>

namespace coop::dev::host_window_drill::steps {

// What is pressed, in order.
enum class Press { Row, Backup, Next, StepBack, HostBack, RulesTab, RuleBool, RuleDifficulty, ConnDirect, Hidden, Host, Pill };

enum class Step {
    WaitReady, WaitBrowser, OpenHost, WaitHost, PickSave, Scroll, Aim, Down, Up, Settled, WaitPreview, ShotLag,
    WaitStepTwo, WaitClosed, WaitRules, WaitWorld, Done
};

// What the press is called in a verdict line.
const char* PressName(Press p);

// What a step waits on, for the INVALID that names it; the press names the one a press step waits for.
std::string StepWaits(Step s, Press p);

}  // namespace coop::dev::host_window_drill::steps
