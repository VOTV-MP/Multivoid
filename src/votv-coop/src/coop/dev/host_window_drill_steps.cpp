// coop/dev/host_window_drill_steps.cpp -- see coop/dev/host_window_drill_steps.h.

#include "host_window_drill_steps.h"

namespace coop::dev::host_window_drill::steps {

const char* PressName(Press p) {
    switch (p) {
    case Press::Row:      return "the save row that holds a screenshot";
    case Press::Backup:   return "a backup row";
    case Press::Next:     return "Next";
    case Press::StepBack: return "Back on step two";
    case Press::HostBack: return "Back on the hosting window";
    case Press::RulesTab: return "the World rules tab";
    case Press::RuleBool: return "the row of the bool rule";
    case Press::RuleDifficulty: return "the row of the difficulty rule";
    case Press::ConnDirect: return "the Direct connection card";
    case Press::Hidden:   return "the row that hides the session from the server browser";
    case Press::Host:     return "Host on step two";
    case Press::Pill:     return "the pill of a mode the game offers";
    }
    return "?";
}

std::string StepWaits(Step s, Press p) {
    switch (s) {
    case Step::WaitReady:   return "the MULTIPLAYER button to be injected";
    case Step::WaitBrowser: return "the browser to show and lay out";
    case Step::OpenHost:    return "the browser to close for the hosting window";
    case Step::WaitHost:    return "the hosting window to show with the saves listed";
    case Step::PickSave:    return "the save files to be read";
    case Step::Scroll:      return "the chosen save's row to scroll into the list's view";
    case Step::Aim:         return std::string("the posted pointer to be on ") + PressName(p);
    case Step::Down:        return "the button-down message to be posted";
    case Step::Up:          return "the button-up message to be posted";
    case Step::Settled:     return std::string("the press on ") + PressName(p) + " to be read";
    case Step::WaitPreview: return "the window to answer its screenshot request";
    case Step::ShotLag:     return "the capture";
    case Step::WaitStepTwo: return "step two to show";
    case Step::WaitClosed:  return "the hosting window to close";
    case Step::WaitRules:   return "the rules of the chosen world to be read";
    case Step::WaitWorld:   return "the host's world to come up (rig: READY hosting)";
    case Step::Done:        return "nothing";
    }
    return "?";
}

}  // namespace coop::dev::host_window_drill::steps
