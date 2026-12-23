// coop/dev/host_tools_drill_tabs.cpp -- see coop/dev/host_tools_drill_shared.h. The Events tab (one harmless event run, one
// dangerous event asked and taken back), the Creatures tab (one creature spawned) and the World tab (points added and taken
// back). A guest looks at what it is offered and changes nothing on them.

#include "host_tools_drill_shared.h"

#include "coop/cheats/cheat_request.h"
#include "coop/world/event_fire_sync.h"
#include "ui/host_tools/host_tools_creatures.h"
#include "ui/host_tools/host_tools_event_pane.h"
#include "ui/host_tools/host_tools_events.h"
#include "ui/host_tools/host_tools_world.h"
#include "ui/native_row_list.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/world/economy.h"

#include <string>

namespace coop::dev::host_tools_drill {
namespace {

namespace CH = coop::cheats;
namespace CR = ui::host_tools::creatures;
namespace EF = coop::event_fire_sync;
namespace EP = ui::host_tools::event_pane;
namespace EV = ui::host_tools::events;
namespace P  = ue_wrap::profile;
namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;
namespace WD = ui::host_tools::world;

// Safe, and its one effect is countable: a salt pile and a heart dropped far from the players.
constexpr const char* kRunEvent = "salt";
constexpr const wchar_t* kRunEventClass = L"saltpile_C";
// Dangerous and a story event: the host is asked first, and a guest is not offered it. The drill takes the question back.
constexpr const char* kAskEvent = "break_RomeoSierra";
constexpr const char* kCreature = "kerfurOmega";

bool Enabled(void* button) {
    const auto enabled = U::WidgetIsEnabled(button);
    return enabled && *enabled;
}

// Scrolls the list to the named row and clicks it; true once the click was handled.
bool PressRow(ui::native_row_list::List* list, int rank, const char* what) {
    if (!list || rank < 0) return false;
    list->ScrollToRank(rank);
    return Press(list->ButtonOfRank(rank), what);
}

// ---- Events ----------------------------------------------------------------------------------------------------------------

void EventsListed() {
    const int run = EV::DevRankOf(kRunEvent), ask = EV::DevRankOf(kAskEvent);
    if (!Await(run >= 0 && (IsHost() ? ask >= 0 : ask < 0), "the Events tab lists '%s' at %d and '%s' at %d for a %s",
               kRunEvent, run, kAskEvent, ask, RoleName()))
        return;
    if (!IsHost()) UE_LOGI("host_tools_drill: guest: offered '%s' and not '%s'", kRunEvent, kAskEvent);
    Next();
}

void EventSteps(Step step) {
    switch (step) {
    case Step::EventPick:
        if (PressRow(EV::DevList(), EV::DevRankOf(kRunEvent), "the event's row")) Next();
        return;
    case Step::EventPicked:
    case Step::AskPicked: {
        const char* const want = step == Step::EventPicked ? kRunEvent : kAskEvent;
        if (!Await(std::string(EP::DevPicked()) == want, "the pane shows '%s', not '%s'", EP::DevPicked(), want)) return;
        Next();
        return;
    }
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
    case Step::AskPick:
        if (PressRow(EV::DevList(), EV::DevRankOf(kAskEvent), "the dangerous event's row")) Next();
        return;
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

// ---- Creatures -------------------------------------------------------------------------------------------------------------

void CreatureSteps(Step step) {
    switch (step) {
    case Step::CreaturePick:
        if (PressRow(CR::DevList(), CR::DevRankOf(kCreature), "the creature's row")) Next();
        return;
    case Step::CreaturePicked:
        if (!Await(CR::DevPicked() == kCreature, "the click on the row picked '%s', not '%s'", CR::DevPicked().c_str(),
                   kCreature))
            return;
        Next();
        return;
    case Step::CreatureSpawn:
        if (g.sub == 0) {
            g.counted = Count(P::name::NpcClass_KerfurOmega);
            g.sub = 1;
        }
        if (Press(CR::DevSpawnButton(), "the creature's Spawn button")) Next();
        return;
    case Step::CreatureSpawned:
        if (!AwaitSlow(Count(P::name::NpcClass_KerfurOmega) > g.counted, "Spawn was pressed and %d kerfurs stand, %d before",
                       Count(P::name::NpcClass_KerfurOmega), g.counted))
            return;
        UE_LOGI("host_tools_drill: host: a %s spawned from the Creatures tab", kCreature);
        Next();
        return;
    default:
        return;
    }
}

// ---- World -----------------------------------------------------------------------------------------------------------------

// The balance the tab shows and the game's own agree on `want`.
bool Balance(int want) {
    int shown = 0;
    int32_t real = 0;
    return WD::DevShownPoints(shown) && ue_wrap::economy::ReadPoints(&real) && shown == want && real == want;
}

void PointSteps(Step step) {
    switch (step) {
    case Step::PointsAdd:
    case Step::PointsTake: {
        const int amount = step == Step::PointsAdd ? kPoints : -kPoints;
        if (g.sub == 0) {
            int32_t real = 0;
            if (!Enabled(WD::DevStepButton(amount)) || !ue_wrap::economy::ReadPoints(&real)) return;
            if (step == Step::PointsAdd) g.points = real;
            g.sub = 1;
        }
        if (!Press(WD::DevStepButton(amount), "a points button")) return;
        if (step == Step::PointsAdd) g.pointsAdded = true;
        Next();
        return;
    }
    case Step::PointsAdded:
        if (!AwaitSlow(Balance(g.points + kPoints), "+%d was pressed and the balance does not read %d", kPoints,
                       g.points + kPoints))
            return;
        Next();
        return;
    case Step::PointsTaken:
        if (!AwaitSlow(Balance(g.points), "-%d was pressed and the balance does not read %d again", kPoints, g.points)) return;
        g.pointsAdded = false;
        UE_LOGI("host_tools_drill: host: the World tab added %d points and took them back, %d as before", kPoints, g.points);
        Next();
        return;
    default:
        return;
    }
}

}  // namespace

void TabsStep(Step step) {
    switch (step) {
    case Step::PressEvents:
        if (Press(TabButton("Events"), "the Events tab")) Next();
        return;
    case Step::DrawnEvents: DrawnStep("Events"); return;
    case Step::EventsListed: EventsListed(); return;
    case Step::EventPick:
    case Step::EventPicked:
    case Step::EventRun:
    case Step::EventRan:
    case Step::AskPick:
    case Step::AskPicked:
    case Step::AskRun:
    case Step::AskShown:
    case Step::AskBack:
    case Step::AskGone: EventSteps(step); return;
    case Step::PressCreatures:
        if (Press(TabButton("Creatures"), "the Creatures tab")) Next();
        return;
    case Step::DrawnCreatures: DrawnStep("Creatures"); return;
    case Step::CreaturePick:
    case Step::CreaturePicked:
    case Step::CreatureSpawn:
    case Step::CreatureSpawned: CreatureSteps(step); return;
    case Step::PressWorld:
        if (Press(TabButton("World"), "the World tab")) Next();
        return;
    case Step::DrawnWorld:
        if (CurrentTab() == "World" && WD::DevClockShown() != IsHost()) {
            Finish(RV::Outcome::Fail, "the World tab's clock stands %d for a %s", WD::DevClockShown() ? 1 : 0, RoleName());
            return;
        }
        DrawnStep("World");
        return;
    case Step::PointsAdd:
    case Step::PointsAdded:
    case Step::PointsTake:
    case Step::PointsTaken: PointSteps(step); return;
    default: return;
    }
}

}  // namespace coop::dev::host_tools_drill
