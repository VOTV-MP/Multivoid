// coop/dev/host_tools_drill_shared.h -- what the two halves of the Tools window drill (coop/dev/host_tools_drill.h) share:
// the steps, the state of this peer's run, the verdict and the waits. host_tools_drill.cpp holds the scripts and the peers'
// part, host_tools_drill_window.cpp the checks of the window itself. Game thread only.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <string>

namespace coop::dev::host_tools_drill {

enum class Step {
    Ready, Open, TabsAtOpen, DrawnMyself, WaitGrant, Followed, PressItems, Listed, SearchFocus, Narrowed, Restored, PickRow,
    Picked, CountFocus, CountLetter, CountDigit, CountOver, CountLeave, CountHeld, CountOne, SpawnReady, Spawn, Spawned,
    PressMyself, DrawnMyselfTab, CatchBegin, CatchEscape, CatchKept, CatchAgain, Bound, Grant, AwaitSpawned, Revoke,
    AwaitHeld, OnItems, AwaitRevoke, FollowedGone, Escape, Closed, Reopen, PressClose, ClosedAgain, Done
};

inline constexpr const char* kItem = "crowbar";
// The guest's line that its Spawn was answered, which the host's part waits for.
inline constexpr const char* kSpawned = "[HTD] guest spawned";
inline constexpr const char* kEvent = "arirGraff_4";   // the event the cheat drill binds too; a key of it is cleared again
// Game ticks an effect may take to reach the screen once its cause has happened: after them it never will.
inline constexpr int kFollowTicks = 30;
inline constexpr int kDrawnTicks = 10;   // the layout of a tab's first painted frames has settled

struct State {
    int         ticks = 0;          // ticks an effect has been waited for in this step
    int         drawn = 0;          // ticks a drawn tab has stood
    int         allRows = 0;        // the rows the list shows with no search
    int         world = 0;          // the items standing before a spawn
    uint32_t    statusEvents = 0;   // changes of the last request's status
    uint32_t    statusBase = 0;
    uint32_t    acceptedBase = 0;
    bool        bound = false;      // the host bound kEvent and has to clear it
};
extern State g;

bool IsHost();
const char* RoleName();

// The verdict, said once; the run stops and what it changed goes back.
void Finish(coop::rig_verdict::Outcome o, const char* fmt, ...);
// The script's next step.
void Next();
// True once `holds`; a FAIL once what was posted has been read and the follow ticks have passed without it.
bool Await(bool holds, const char* fmt, ...);
// True once the posted click on `widget` has been handled to its end; an unrecoverable click ends the run.
bool Press(void* widget, const char* what);
// A post that found no game window ends the run.
void Posted(bool ok);
// The window's tabs by their msgids, in order, and the open one ("none" while closed).
std::string Strip();
std::string CurrentTab();
// How many of kItem stand in this peer's world.
int Standing();

// The window's own checks, one call per tick of its step.
void WindowStep(Step step);

}  // namespace coop::dev::host_tools_drill
