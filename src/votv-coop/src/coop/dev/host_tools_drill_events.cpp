// coop/dev/host_tools_drill_events.cpp -- see coop/dev/host_tools_drill_shared.h. The Events tab: a safe event run, a
// dangerous one asked and taken back, a kind header folded and unfolded, the pane's Bind and Clear, a key catch begun for
// the window's close, Complete now on an event behind a level volume, and Run it on a dangerous event. A guest looks at
// what it is offered and begins a key catch for the host's revoke.

#include "host_tools_drill_shared.h"

#include "coop/cheats/cheat_request.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/event_force.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/world/event_fire_sync.h"
#include "ui/host_tools/event_binds.h"
#include "ui/host_tools/host_tools_event_pane.h"
#include "ui/host_tools/host_tools_events.h"
#include "ui/native_row_list.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>

namespace coop::dev::host_tools_drill {
namespace {

namespace CF = coop::config;
namespace CH = coop::cheats;
namespace CR = coop::config_registry;
namespace EB = ui::host_tools::event_binds;
namespace EF = coop::event_fire_sync;
namespace EP = ui::host_tools::event_pane;
namespace EV = ui::host_tools::events;
namespace FB = coop::dev::event_force;
namespace Hands = coop::dev::host_tools_drill::input;
namespace RV = coop::rig_verdict;

constexpr const wchar_t* kRunEventClass = L"saltpile_C";
// Dangerous and a story event, the first under the first header: the host is asked first, and a guest is not offered it.
// The drill takes this question back.
constexpr const char* kAskEvent = "break_RomeoSierra";
// Safe and behind a level volume, whose count of walk-ins left is what Complete now spends.
constexpr const char* kBoxEvent = "arirEgg";
// Dangerous, and its one effect is a flag on the ATV that only a driver sets off: the drill confirms it, reads the flag,
// drives nothing and clears it.
constexpr const char* kRunItEvent = "atvExplode";

unsigned g_earlyBase = 0;   // the question's ignored clicks before the drill's early one

// Scrolls the list to the row and clicks it; true once the click was handled.
bool PressRow(ui::native_row_list::List* list, int rank, const char* what) {
    if (!list || rank < 0) return false;
    list->ScrollToRank(rank);
    return Press(list->ButtonOfRank(rank), what);
}

void PickStep(const char* event, const char* what) {
    if (PressRow(EV::DevList(), EV::DevRankOf(event), what)) Next();
}

void PickedStep(const char* event) {
    if (!Await(std::string(EP::DevPicked()) == event, "the pane shows '%s', not '%s'", EP::DevPicked(), event)) return;
    Next();
}

void EventsListed() {
    const int run = EV::DevRankOf(kRunEvent), ask = EV::DevRankOf(kAskEvent);
    if (!Await(run >= 0 && (IsHost() ? ask >= 0 : ask < 0), "the Events tab lists '%s' at %d and '%s' at %d for a %s",
               kRunEvent, run, kAskEvent, ask, RoleName()))
        return;
    if (!IsHost()) UE_LOGI("host_tools_drill: guest: offered '%s' and not '%s'", kRunEvent, kAskEvent);
    Next();
}

// A question that goes away by itself fails; one that takes no click yet is waited for, within the step's own bound.
bool QuestionTakesClicks(const char* event) {
    if (!Await(EP::DevAsking(), "the question on '%s' went away by itself", event)) return false;
    return EP::DevQuestionTakesClicks();
}

// ---- running, and the question ----------------------------------------------------------------------------------------------

void RunSteps(Step step) {
    switch (step) {
    case Step::EventRun:
        if (g.sub == 0) {
            if (!Enabled(EP::DevRunButton())) return;
            g.fires = EF::HostFireCount();
            g.counted = Count(kRunEventClass);
            g.statusBase = g.statusEvents;
            g.sub = 1;
        }
        if (Press(EP::DevRunButton(), "the Run event button")) Next();
        return;
    case Step::EventRan: {
        if (EP::DevAsking()) {
            Finish(RV::Outcome::Fail, "the safe event '%s' asked for a confirmation", kRunEvent);
            return;
        }
        if (!Await(g.statusEvents != g.statusBase, "Run event was pressed and no request was made")) return;
        const CH::Status s = CH::LastStatus();
        if (s.op != coop::net::CheatOp::Event || s.reason != coop::net::CheatReason::Ok) {
            Finish(RV::Outcome::Fail, "running '%s' came to '%s'", kRunEvent, CH::StatusLine(s).c_str());
            return;
        }
        if (!AwaitSlow(EF::HostFireCount() > g.fires && Count(kRunEventClass) > g.counted,
                       "'%s' was run: %u fires seen and %d piles stand, %d before", kRunEvent,
                       EF::HostFireCount() - g.fires, Count(kRunEventClass), g.counted))
            return;
        UE_LOGI("host_tools_drill: host: '%s' ran from the tab, a salt pile stands", kRunEvent);
        Next();
        return;
    }
    case Step::AskRun:
        if (g.sub == 0) {
            if (!Enabled(EP::DevRunButton())) return;
            g.fires = EF::HostFireCount();
            g.statusBase = g.statusEvents;
            g.sub = 1;
        }
        if (Press(EP::DevRunButton(), "the Run event button")) Next();
        return;
    case Step::AskShown:
        if (g.statusEvents != g.statusBase) {
            Finish(RV::Outcome::Fail, "the dangerous event '%s' ran without asking", kAskEvent);
            return;
        }
        if (!Await(EP::DevAsking(), "Run event on '%s' raised no question", kAskEvent)) return;
        Next();
        return;
    case Step::AskBack:
        if (g.sub == 0) {
            if (!QuestionTakesClicks(kAskEvent)) return;
            g.sub = 1;
        }
        if (Press(EP::DevBackButton(), "the Back button")) Next();
        return;
    case Step::AskGone:
        if (!Await(!EP::DevAsking(), "Back was pressed and the question stands")) return;
        if (++g.drawn < kFollowTicks) return;   // a fire the press had also asked for would have been answered by now
        if (g.statusEvents != g.statusBase || EF::HostFireCount() != g.fires) {
            Finish(RV::Outcome::Fail, "Back was pressed and '%s' was asked for all the same", kAskEvent);
            return;
        }
        UE_LOGI("host_tools_drill: host: '%s' asked first, Back took it away", kAskEvent);
        Next();
        return;
    default:
        return;
    }
}

// ---- a kind header ----------------------------------------------------------------------------------------------------------

// The list opens on a header at rank 0 and `kAskEvent` under it, so a fold takes that row away.
void HeaderSteps(Step step) {
    switch (step) {
    case Step::HeaderFold:
        if (g.sub == 0) {
            if (EV::DevRankOf(kAskEvent) != 1) {
                Finish(RV::Outcome::Invalid, "the list does not open on the header of '%s'", kAskEvent);
                return;
            }
            g.rows = EV::DevCount();
            g.sub = 1;
        }
        if (PressRow(EV::DevList(), 0, "the first header")) Next();
        return;
    case Step::HeaderFolded:
        if (!Await(EV::DevCount() < g.rows && EV::DevRankOf(kAskEvent) < 0, "the header was clicked: %d rows, %d before",
                   EV::DevCount(), g.rows))
            return;
        Next();
        return;
    case Step::HeaderUnfold:
        if (PressRow(EV::DevList(), 0, "the first header")) Next();
        return;
    case Step::HeaderUnfolded:
        if (!Await(EV::DevCount() == g.rows && EV::DevRankOf(kAskEvent) == 1,
                   "the header was clicked again: %d rows, %d before the fold", EV::DevCount(), g.rows))
            return;
        UE_LOGI("host_tools_drill: host: a header folded its kind and unfolded it");
        Next();
        return;
    default:
        return;
    }
}

// ---- the pane's key ---------------------------------------------------------------------------------------------------------

void KeySteps(Step step) {
    switch (step) {
    case Step::PaneBind:
        // A modifier the person at the machine holds would be bound with the key.
        if (::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_SHIFT) < 0 || ::GetKeyState(VK_MENU) < 0) return;
        if (!g.saved.binds) g.saved.binds = EB::DevSaveBinds();
        if (Press(EP::DevBindButton(), "the pane's Bind button")) Next();
        return;
    case Step::PaneCatching:
        if (!Await(EB::ReadBindView().capturing == kRunEvent, "Bind was pressed and the key catch is for '%s', not '%s'",
                   EB::ReadBindView().capturing.c_str(), kRunEvent))
            return;
        Next();
        return;
    case Step::PaneKey:
        Posted(Hands::Key(VK_F8));
        Next();
        return;
    case Step::PaneBound:
        if (!Await(EB::EventBindText(kRunEvent) == "F8" && EB::ReadBindView().capturing.empty(),
                   "F8 posted into the pane's key catch bound '%s'", EB::EventBindText(kRunEvent).c_str()))
            return;
        Next();
        return;
    case Step::PaneClear:
        if (g.sub == 0) {
            if (!AwaitSlow(Enabled(EP::DevClearButton()), "a bound event's Clear is greyed")) return;
            g.sub = 1;
        }
        if (Press(EP::DevClearButton(), "the pane's Clear button")) Next();
        return;
    case Step::PaneCleared:
        if (!Await(EB::EventBindText(kRunEvent).empty(), "Clear was pressed and the event keeps '%s'",
                   EB::EventBindText(kRunEvent).c_str()))
            return;
        UE_LOGI("host_tools_drill: host: the pane's Bind took F8 and Clear took it away");
        Next();
        return;
    default:
        return;
    }
}

// ---- Complete now -----------------------------------------------------------------------------------------------------------

void CompleteSteps(Step step) {
    // Native code spends the volume with no signal, so it is read (event_force walks at most once a second).
    FB::RequestRefresh();
    const FB::BoxStatus box = FB::StatusFor(kBoxEvent);
    switch (step) {
    case Step::Complete:
        if (g.sub == 0) {
            if (!box.resolved || box.shots <= 0) {
                if (++g.ticks > kSlowTicks)
                    Finish(RV::Outcome::Invalid, "'%s' has no unused volume in this world (found %d, left %d)", kBoxEvent,
                           box.resolved ? 1 : 0, box.shots);
                return;
            }
            g.sub = 1;
        }
        if (Press(EP::DevForceButton(), "the Complete now button")) Next();
        return;
    case Step::Completed:
        if (!AwaitSlow(box.shots == 0, "Complete now was pressed and the volume of '%s' has %d left", kBoxEvent, box.shots))
            return;
        UE_LOGI("host_tools_drill: host: Complete now spent the volume of '%s'", kBoxEvent);
        Next();
        return;
    default:
        return;
    }
}

// ---- Run it ------------------------------------------------------------------------------------------------------------------

// A press on Run it as soon as the question stands, as the second press of a double click on Run event would come: it must
// run nothing. True once it was judged and the question takes a click again.
bool EarlyRunItHeld() {
    if (g.sub == 0) {
        static const bool s_red = CF::ResolveEnum(CR::rows::host_tools_drill_red) == "run_it_early";
        EP::DevAnswerEarly(s_red);
        g_earlyBase = EP::DevEarlyClicks();
        g.sub = 1;
    }
    if (g.sub == 1) {
        if (!Press(EP::DevRunItButton(), "the Run it button, at once")) return false;
        g.sub = 2;
    }
    if (g.sub == 2) {
        if (g.statusEvents != g.statusBase || !EP::DevAsking()) {
            const bool late = EP::DevRunItAgeMs() >= static_cast<int>(::GetDoubleClickTime());
            Finish(late ? RV::Outcome::Invalid : RV::Outcome::Fail, "a press on Run it, its click begun %d ms after the question, ran '%s'%s",
                   EP::DevRunItAgeMs(), kRunItEvent, late ? ", too late to be judged as a double click's" : "");
            return false;
        }
        if (!Await(EP::DevEarlyClicks() != g_earlyBase, "the press on Run it did not reach the question")) return false;
        UE_LOGI("host_tools_drill: host: a press on Run it, its click begun %d ms after the question, ran nothing", EP::DevRunItAgeMs());
        g.sub = 3;
    }
    if (g.sub == 3) {
        if (!QuestionTakesClicks(kRunItEvent)) return false;
        Hands::Forget();   // the next press is a new one
        g.sub = 4;
    }
    return true;
}

void RunItSteps(Step step) {
    int readable = 0;
    switch (step) {
    case Step::DangerRun:
        if (g.sub == 0) {
            if (!Enabled(EP::DevRunButton())) return;
            const int armed = Trapped(readable);
            if (readable == 0 || armed != 0) {
                Finish(RV::Outcome::Invalid, "before '%s', %d ATVs have a trap that reads and %d are armed", kRunItEvent,
                       readable, armed);
                return;
            }
            g.saved.trap = true;   // from here on a press may arm it
            g.statusBase = g.statusEvents;
            g.sub = 1;
        }
        if (Press(EP::DevRunButton(), "the Run event button")) Next();
        return;
    case Step::DangerAsked:
        if (g.statusEvents != g.statusBase) {
            Finish(RV::Outcome::Fail, "the dangerous event '%s' ran without asking", kRunItEvent);
            return;
        }
        if (!Await(EP::DevAsking(), "Run event on '%s' raised no question", kRunItEvent)) return;
        Next();
        return;
    case Step::DangerRunIt:
        if (!EarlyRunItHeld()) return;
        if (Press(EP::DevRunItButton(), "the Run it button")) Next();
        return;
    case Step::DangerRan: {
        if (!Await(g.statusEvents != g.statusBase, "Run it was pressed and no request was made")) return;
        const CH::Status s = CH::LastStatus();
        if (s.op != coop::net::CheatOp::Event || s.reason != coop::net::CheatReason::Ok || EP::DevAsking()) {
            Finish(RV::Outcome::Fail, "Run it on '%s' came to '%s', the question %d", kRunItEvent, CH::StatusLine(s).c_str(),
                   EP::DevAsking() ? 1 : 0);
            return;
        }
        const int armed = Trapped(readable);
        if (!AwaitSlow(armed == 1, "'%s' was confirmed and %d ATVs are armed", kRunItEvent, armed)) return;
        UE_LOGI("host_tools_drill: host: Run it ran '%s', the ATV's trap is armed", kRunItEvent);
        Next();
        return;
    }
    default:
        return;
    }
}

}  // namespace

bool EventsStep(Step step) {
    switch (step) {
    case Step::PressEvents:
        if (Press(TabButton("Events"), "the Events tab")) Next();
        return true;
    case Step::DrawnEvents: DrawnStep("Events"); return true;
    case Step::EventsListed: EventsListed(); return true;
    case Step::EventPick: PickStep(kRunEvent, "the event's row"); return true;
    case Step::EventPicked: PickedStep(kRunEvent); return true;
    case Step::AskPick: PickStep(kAskEvent, "the dangerous event's row"); return true;
    case Step::AskPicked: PickedStep(kAskEvent); return true;
    case Step::CompletePick: PickStep(kBoxEvent, "the volume event's row"); return true;
    case Step::CompletePicked: PickedStep(kBoxEvent); return true;
    case Step::DangerPick: PickStep(kRunItEvent, "the dangerous event's row"); return true;
    case Step::DangerPicked: PickedStep(kRunItEvent); return true;
    case Step::EventRun:
    case Step::EventRan:
    case Step::AskRun:
    case Step::AskShown:
    case Step::AskBack:
    case Step::AskGone: RunSteps(step); return true;
    case Step::HeaderFold:
    case Step::HeaderFolded:
    case Step::HeaderUnfold:
    case Step::HeaderUnfolded: HeaderSteps(step); return true;
    case Step::PaneBind:
    case Step::PaneCatching:
    case Step::PaneKey:
    case Step::PaneBound:
    case Step::PaneClear:
    case Step::PaneCleared: KeySteps(step); return true;
    case Step::Complete:
    case Step::Completed: CompleteSteps(step); return true;
    case Step::DangerRun:
    case Step::DangerAsked:
    case Step::DangerRunIt:
    case Step::DangerRan: RunItSteps(step); return true;
    default: return false;
    }
}

}  // namespace coop::dev::host_tools_drill
