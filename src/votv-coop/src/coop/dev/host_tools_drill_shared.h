// coop/dev/host_tools_drill_shared.h -- what the parts of the Tools window drill (coop/dev/host_tools_drill.h) share: the
// steps, the state of this peer's run, the verdict, the waits and the look-ups. host_tools_drill.cpp holds the scripts and
// the peers' part, host_tools_drill_items.cpp the Items tab, host_tools_drill_tabs.cpp the Events, Creatures and World
// tabs, host_tools_drill_myself.cpp the Myself tab and the key catch. Game thread only.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::director { struct BackgroundWalk; }

namespace coop::dev::host_tools_drill {

enum class Step {
    Ready, WalkAway, Open, TabsAtOpen, DrawnMyself, WaitGrant, Followed,
    Teleport, Teleported,
    PressItems, Listed, SearchFocus, Narrowed, Restored, SearchEscape, SearchLeft, PickRow, Picked, CountFocus, CountLetter,
    CountDigit, CountOver, CountLeave, CountHeld, CountOne, CountEscape, CountLeft, SpawnReady, Spawn, Spawned,
    MenuOffered, MenuClick, MenuFollowed, MenuBack, MenuRestored, TargetStep, TargetSet, DoubleClick, DoubleSpawned,
    PressEvents, DrawnEvents, EventsListed, EventPick, EventPicked, EventRun, EventRan, AskPick, AskPicked, AskRun, AskShown,
    AskBack, AskGone,
    PressCreatures, DrawnCreatures, CreaturePick, CreaturePicked, CreatureSpawn, CreatureSpawned,
    PressWorld, DrawnWorld, PointsAdd, PointsAdded, PointsTake, PointsTaken,
    PressMyself, DrawnMyselfTab, Unstuck, UnstuckLanded, Hurt, HealPress, Healed,
    CatchBegin, CatchEscape, CatchKept, CatchAgain, Bound,
    Grant, AwaitSpawned, Revoke, AwaitHeld, OnItems, AwaitRevoke, FollowedGone, Escape, Closed, Reopen, PressClose,
    ClosedAgain, Done
};

inline constexpr const char* kItem = "crowbar";
inline constexpr const wchar_t* kItemClass = L"prop_crowbar_C";
// The guest's line that its Spawn was answered, which the host's part waits for, and its line that it stands away.
inline constexpr const char* kSpawned = "[HTD] guest spawned";
inline constexpr const char* kGuestReady = "[HTD] guest ready";
inline constexpr const char* kEvent = "arirGraff_4";   // the event the cheat drill binds too; a key of it is cleared again
// Game ticks an effect may take to reach the screen once its cause has happened: after them it never will.
inline constexpr int kFollowTicks = 30;
inline constexpr int kSlowTicks = 600;   // for an effect behind a timed read or a spawn the game queues
inline constexpr int kDrawnTicks = 10;   // the layout of a tab's first painted frames has settled
inline constexpr int kPoints = 100;      // what the drill adds to the balance and takes back

struct State {
    int         ticks = 0;          // ticks an effect has been waited for in this step
    int         drawn = 0;          // ticks a drawn tab has stood
    int         sub = 0;            // the half of a step that takes two clicks
    int         allRows = 0;        // the rows the list shows with no search
    int         world = 0;          // the items standing before a spawn
    uint32_t    statusEvents = 0;   // changes of the last request's status
    uint32_t    statusBase = 0;
    uint32_t    acceptedBase = 0;
    bool        bound = false;      // the host bound kEvent and has to clear it
    bool        menuWas = false;    // the Sandbox switch before the click
    bool        menuFlipped = false;   // the host turned it and has to turn it back
    bool        pointsAdded = false;   // the host added points and has to take them back
    int         points = 0;         // the balance before the step's change
    unsigned    fires = 0;          // the host's fires before a press
    int         counted = 0;        // the actors of the class under test before a press
    uint64_t    clickMs = 0;        // when the first click of a double click was handled
    uint64_t    gapMs = 0;          // and how long after it the second was
    std::vector<void*> before;      // the items standing before a double click
    unsigned    landed = 0;         // the self-teleport's outcomes before a press
    unsigned    refused = 0;
    std::shared_ptr<coop::director::BackgroundWalk> walk;   // the guest's walk away from the host
};
extern State g;

bool IsHost();
const char* RoleName();

// The verdict, said once; the run stops and what it changed goes back.
void Finish(coop::rig_verdict::Outcome o, const char* fmt, ...);
// The script's next step.
void Next();
// True once `holds`; a FAIL once what was posted has been read and `ticks` (kFollowTicks for Await) have passed without it.
bool Await(bool holds, const char* fmt, ...);
bool AwaitSlow(bool holds, const char* fmt, ...);
// True once the posted click on `widget` has been handled to its end; an unrecoverable click ends the run.
bool Press(void* widget, const char* what);
// A post that found no game window ends the run.
void Posted(bool ok);
// The window's tabs by their msgids, in order, and the open one ("none" while closed).
std::string Strip();
std::string CurrentTab();
void* TabButton(const char* name);
// The live actors of a class, and the number of them.
std::vector<void*> Actors(const wchar_t* className);
int Count(const wchar_t* className);
// The "DRAWN <tab>" line and its picture.
void Drawn(const char* tab);
// A tab's button was pressed: once it is open and its first frames have settled, draws it and goes on.
void DrawnStep(const char* tab);

// The parts, one call per tick of their step.
void ItemsStep(Step step);
void TabsStep(Step step);
void MyselfStep(Step step);

}  // namespace coop::dev::host_tools_drill
