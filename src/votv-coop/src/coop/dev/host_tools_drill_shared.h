// coop/dev/host_tools_drill_shared.h -- what the parts of the Tools window drill (coop/dev/host_tools_drill.h) share: the
// steps, the state of this peer's run, the verdict, the waits and the look-ups. host_tools_drill.cpp holds the scripts and
// the peers' part; _menu_key holds the F1 checks, _items, _events, _creatures, _world and _myself those of one tab each,
// _restore what the run
// changed and puts back, _reads the look-ups (the cheat drill reads the strip through them too). Game thread only.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coop::director { struct BackgroundWalk; }

namespace coop::dev::host_tools_drill {

enum class Step {
    Ready, WalkAway, KeyOpen, KeyOpened, KeyClose, KeyClosed, KeyPause, KeyPauseShown, KeyUnderPause, KeyPauseHeld,
    KeyPauseGone, KeyDialog, KeyDialogShown, KeyUnderDialog, KeyDialogHeld, KeyDialogGone, Open, TabsAtOpen, DrawnMyself, AwaitClock, WaitGrant, Followed,
    Teleport, Teleported,
    PressItems, Listed, SearchFocus, Narrowed, Restored, TalkTyped, TalkErased, SearchEscape, SearchLeft, PickRow, Picked, CountFocus, CountLetter,
    CountDigit, CountOver, CountLeave, CountHeld, CountOne, CountEscape, CountLeft, SpawnReady, Spawn, Spawned,
    MenuOffered, MenuClick, MenuFollowed, MenuBack, MenuRestored, TargetStep, TargetSet, DoubleClick, DoubleSpawned,
    PressEvents, DrawnEvents, EventsListed, EventPick, EventPicked, EventRun, EventRan, AskPick, AskPicked, AskRun, AskShown,
    AskBack, AskGone, HeaderFold, HeaderFolded, HeaderUnfold, HeaderUnfolded,
    PaneBind, PaneCatching, PaneKey, PaneBound, PaneClear, PaneCleared, CloseUnderCatch, CatchCancelled,
    CompletePick, CompletePicked, Complete, Completed,
    DangerPick, DangerPicked, DangerRun, DangerAsked, DangerRunIt, DangerRan,
    PressCreatures, DrawnCreatures, CreaturePick, CreaturePicked, CreatureSpawn, CreatureSpawned,
    PressWorld, DrawnWorld, PointsAdd, PointsAdded, PointsTake, PointsTaken,
    AmountType, AmountAdd, AmountAdded, AmountRemove, AmountRemoved,
    ClockHour, ClockMinute, ClockSet, ClockStands, ClockGuest, BackHour, BackMinute, BackSet, BackStands,
    SnowPress, SnowOn, SnowBack, SnowOff,
    PressMyself, DrawnMyselfTab, Hurt, HealPress, Healed,
    CamPress, CamOn, CamBack, CamOff, PressDeveloper, DrawnDeveloperTab, ReadoutPress, ReadoutOn, ReadoutBack, ReadoutOff,
    CatchBegin, CatchEscape, CatchKept, CatchAgain, Bound,
    Grant, AwaitSpawned, Revoke, AwaitHeld, OnEvents, AwaitRevoke, FollowedGone, Escape, Closed, Reopen, PressClose,
    ClosedAgain, Done
};

inline constexpr const char* kItem = "crowbar";
inline constexpr const wchar_t* kItemClass = L"prop_crowbar_C";
// The guest's line that its Spawn was answered, which the host's part waits for, and its line that it stands away.
inline constexpr const char* kSpawned = "[HTD] guest spawned";
inline constexpr const char* kGuestReady = "[HTD] guest ready";
// The host's line that it set the clock, with the hour after it, and the guest's line that its own clock shows it.
inline constexpr const char* kClockLine = "[HTD] clock ";
inline constexpr const char* kSawClock = "[HTD] guest saw clock";
inline constexpr const char* kEvent = "arirGraff_4";   // the event the cheat drill binds too
// Safe, and its one effect is countable: a salt pile and a heart dropped far from the players. The pane's own buttons
// are tried on it, and a guest is offered it.
inline constexpr const char* kRunEvent = "salt";
// Game ticks an effect may take to reach the screen once its cause has happened: after them it never will.
inline constexpr int kFollowTicks = 30;
inline constexpr int kSlowTicks = 600;   // for an effect behind a timed read or a spawn the game queues
inline constexpr int kDrawnTicks = 10;   // the layout of a tab's first painted frames has settled
inline constexpr int kPoints = 100;      // what the drill adds to the balance by a preset and takes back
inline constexpr int kAmount = 250;      // and by the typed amount

// The world's clock: the day as the game shows it, the hour and the minute.
struct Clock {
    int day = 0, hour = 0, minute = 0;
};

// What the run changes, each as it was read before the first change; every ending puts each back.
struct Saved {
    std::optional<float>       food;
    std::optional<int32_t>     points;
    std::optional<std::string> binds;      // every event bind, as ui.event_binds writes them
    std::optional<Clock>       clock;
    std::optional<bool>        snow;
    std::optional<bool>        camera;     // the free camera
    std::optional<bool>        readout;    // the position readout
    bool                       trap = false;   // the host ran the event that traps the ATV
};

struct State {
    int         ticks = 0;          // ticks an effect has been waited for in this step
    int         drawn = 0;          // ticks a drawn tab has stood
    int         sub = 0;            // the half of a step that takes two clicks
    int         allRows = 0;        // the rows the list shows with no search
    int         rows = 0;           // the events list's rows before a fold
    int         world = 0;          // the items standing before a spawn
    uint32_t    statusEvents = 0;   // changes of the last request's status
    uint32_t    statusBase = 0;
    uint32_t    acceptedBase = 0;
    bool        menuWas = false;    // the Sandbox switch before the click
    bool        menuFlipped = false;   // the host turned it and has to turn it back
    bool        granted = false;    // the host set net.allow_player_cheats and has to reset it
    bool        cameraGiven = false;   // the host gave guests the free camera and has to take it back
    int         points = 0;         // the balance before the step's change
    Clock       clockWas;           // the clock before the host set it
    int         clockHour = 0;      // the hour the host sets
    unsigned    fires = 0;          // the host's fires before a press
    int         counted = 0;        // the actors of the class under test before a press
    uint64_t    clickMs = 0;        // when the first click of a double click was handled
    uint64_t    gapMs = 0;          // and how long after it the second was
    std::vector<void*> before;      // the items standing before a double click
    unsigned    landed = 0;         // the self-teleport's outcomes before a press
    unsigned    refused = 0;
    uint32_t    talkTaken = 0;      // presses of the talk key the voice took, before one typed in a box
    uint32_t    talkRefused = 0;    // and those it left to a text field
    std::shared_ptr<coop::director::BackgroundWalk> walk;   // the guest's walk away from the host
    Saved       saved;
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
// A click on `box`, an erasing, and once the box reads empty (`now`, read each tick) `text` typed into it. True once the
// text is posted.
bool Retype(void* box, const std::string& now, const char* text, const char* what);
// Everything the run changed goes back, the guest's right to cheat with it.
void GiveBack();
// The window's tabs by their msgids, in order, and the open one ("none" while closed).
std::string Strip();
// What Strip() reads for the tabs of the rights in `base`: the Developer tab follows them while the developer's switch is
// on, on a guest only with the right to one of its two tools.
std::string Tabs(const char* base);
std::string CurrentTab();
void* TabButton(const char* name);
// The live actors of a class, and the number of them.
std::vector<void*> Actors(const wchar_t* className);
int Count(const wchar_t* className);
// The live ATVs whose trap reads, in `readable`, and how many of them are armed.
int Trapped(int& readable);
// The snow as the game's own cycle holds it; false before the cycle is there.
bool GameSnow(bool& on);
bool Enabled(void* button);
// The "DRAWN <tab>" line and its picture.
void Drawn(const char* tab);
// A tab's button was pressed: once it is open and its first frames have settled, draws it and goes on.
void DrawnStep(const char* tab);

// What the F1 checks left up (the pause menu, the dialog) goes, and the menu key is as it was.
void MenuKeyRestore();

// The parts, one call per tick of their step; false when the step is not that part's.
bool MenuKeyStep(Step step);
bool ItemsStep(Step step);
bool EventsStep(Step step);
bool CreaturesStep(Step step);
bool WorldStep(Step step);
bool MyselfStep(Step step);

}  // namespace coop::dev::host_tools_drill
