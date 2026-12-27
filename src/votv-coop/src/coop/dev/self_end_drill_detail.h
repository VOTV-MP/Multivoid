// coop/dev/self_end_drill_detail.h -- what the drill's files share: the legs, the words on the drill marker, the leg's
// things as this peer sees them, the acts a player makes and the leg's ruling. Impl-private: nothing outside coop/dev
// includes it. Game thread.

#pragma once

#include "coop/props/self_end.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::self_end_drill::detail {

using Vec = ue_wrap::FVector;
using Red = coop::self_end::dev::Red;
using Counts = coop::self_end::Counts;

enum class Mode : uint8_t { Off, Run, Reds, Alone, JoinArmed };
Mode ModeNow();

enum class Kind : uint8_t { Flare, Mine, Lithium, Impostor, Comet, Count };

// `row` is the list_props row a hand takes, null for a thing the host lays in the world.
struct KindDef {
    const char*    name;
    const wchar_t* cls;
    const wchar_t* path;
    const wchar_t* row;
};
const KindDef& Def(Kind kind);

// `Flare`, `Comet` and `Lithium` are long throws, which only the guest's word can blast on the host; `Wall` is the short
// throw, where the two copies race.
enum class Leg : uint8_t { Flare, Wall, Lithium, Mine, Near, Far, Comet, Forged, Armed, Close };
const char* Name(Leg leg);
Kind KindOf(Leg leg);

// ---- the words (self_end_drill.cpp) ----

// One marker a step, all under one tag: the word, the sender's slot and a value. The reliable lane is ordered, so a
// word is behind everything its sender sent before it, a blast and a destroy included.
enum class Word : uint32_t {
    // the host's
    kLeg = 1,    // a leg begins: the leg in the low byte, its red above it
    kAct,        // act now; the value is the thing's element id, 0 for a thing from the hand
    kLookAway,   // turn away from the impostor until it is not rendered
    kStepOff,    // leave the mine
    kLegOver,
    kClose,      // every leg is done: answer behind all sent before
    kDone,
    kAskCopy,    // the host's thing is gone: does the guest's copy stand
    // a client's
    kWorld = 32,
    kReady,
    kActed,      // the client acts now
    kCancelled,  // its copy's ending was cancelled
    kTold,       // it told the host; the value is 1 when the word waited for the element id
    kSkipped,    // the tell was skipped by the red
    kBodyRan,    // its copy ran its own ending
    kEnded,      // its copy is gone
    kOnMine,     // it stands on the mine
    kFar,        // it stands 60 m from the host
    kLooking,    // it renders the far impostor; the value is the metres between them
    kAway,       // it no longer renders it
    kForged,     // the contact it has no right to is sent
    kHave,       // its copy of the thing is here
    kEcho,
    kBlasts,     // the answer to kClose in the mine's join: the blasts applied, bit 8 when its copy is gone
    kWalkedOff,  // its walk over the mine, or off it, is done
    kCopy,       // the answer to kAskCopy: 1 when its copy stands
    kNoStand,    // no stand fits: what refused the candidates, 7 bits each
    kInvalid,    // a Why
};

coop::net::Session* Sess();
const char* Peer();
uint32_t LocalSlot();
void Send(Word w, uint32_t value = 0);              // a client to the host, the host to every client
void SendTo(int slot, Word w, uint32_t value = 0);  // the host
bool NextWord(Word& w, int& slot, uint32_t& value);  // false while none waits

enum class Why : uint32_t {
    NoClass, NoRoom, NoHand, NoThrow, Frozen, NoStand, NoWalk, NoFar, NoThing, NoView, NoAim, NoSend, NoWatch, AtRest,
    NoRender, Count
};
const char* Text(Why why);

void Finish(coop::rig_verdict::Outcome outcome, const std::string& why);
bool Ended();
bool WatchesLive();  // every achievement is cancelled here, and every watch a ruling reads is on
bool WatchRefused();  // one of them was refused at install, so WatchesLive will never hold
void* Me();             // this peer's player, live and at the controls, or null
void GuardHold();       // startInvinc on this peer's player, so no leg kills it
void GuardPut();
void HealthSave();
void HealthRestore();   // health lost in the leg is written back

// ---- the leg's things as this peer sees them (self_end_drill_watch.cpp) ----

struct ViewState {
    bool     seen = false, ended = false;
    void*    actor = nullptr;  // a thing that stands
    uint32_t eid = 0;          // the last element id a thing of this view had
};

// What the ending functions of this view's things did.
struct Tally {
    int bodies = 0;    // ending bodies that ran
    int captures = 0;  // the blasts those bodies made
    bool byWord = false, own = false;  // a body our code called; a body the game called
    int judged = 0;    // impostor verdict ticks whose body ran
    int tickCalls = 0, tickRuns = 0;  // the impostor's ticks called, and those whose body ran
};

void InstallWatches();
bool EndingWatchesOn();       // a refused one would read as a body that did not run
void BeginView(Kind kind);   // things alive now are not the leg's
void CloseView();
void Exclude(void* actor);   // a hand's own actor is not one of the leg's things
ViewState ReadView();
const Tally& TallyNow();
uint32_t TotalCaptures();    // the blasts every ending body of a leg class made since the drill armed
void DestroyView();          // the game's destroy of what stands
void ResetWatch();

// ---- the acts and the small reads (self_end_drill_acts.cpp) ----

enum class Act : uint8_t { ThrowFlare, ThrowFloor, ThrowLithium, ThrowComet, WalkMine, StandMine, StepOff };
enum class ActState : uint8_t { Working, Done, Failed };
// `target` is the mine (null for a throw); `onAct` runs right before the thing is done.
void StartAct(Act act, void* target, void (*onAct)());
ActState TickAct(Why& why);
Why ActWaitsFor();
void CancelAct();
void EmptyHand(Kind kind);  // a throw that did not run leaves the leg's item in the hand
bool ClearDir(void* body, float needCm, Vec& dir);
void* LayThing(Kind kind, const Vec& at);  // on the floor under `at`
// A thing on the floor `aheadCm` along a clear direction of `roomCm` from `body`; null when there is none.
void* LayAhead(void* body, Kind kind, float aheadCm, float roomCm);
void* LayImpostor(void* body);              // beside `body`, its tick held
void* PuppetOf(uint8_t slot);
float Dist(const Vec& a, const Vec& b);
bool SetTickEvery(void* actor, float seconds);
void HoldTick(void* actor);  // no tick until SetTickEvery
bool ReadFlag(void* obj, const wchar_t* name, bool& out);
bool RenderedLately(void* actor, bool& out);
bool AimAt(const Vec& at);   // true once the camera is on it
void AimSky();               // nothing on the ground is rendered
void CalendarForce();        // host: no winter date freezes the water
void CalendarRestore();

// ---- the impostor's walks (self_end_drill_impostor.cpp) ----

constexpr float kApartCm = 6000.f;   // the guest's distance from the host, past the 5000 cm that counts as seeing
constexpr float kStandCm = 5200.f;   // and a stand's from the impostor it is to look at, or not
constexpr float kWalkGoalCm = 150.f;

struct FarSearch {
    int next = 0;                       // the next candidate
    int nav = 0, route = 0, sight = 0;  // the candidates each check refused
};
enum class Found : uint8_t { Searching, Yes, No };
// A navigable point `minCm` and more from `around` with a route from `me`; with `seeing`, one with a clear line to it.
// A few candidates a call.
Found FarPoint(FarSearch& search, void* me, const Vec& around, float minCm, void* seeing, Vec& out);
std::string Refused(const FarSearch& search);  // what a search that found no stand says

// ---- the ruling (self_end_drill_judge.cpp) ----

// A reason a leg fails.
enum class Fault : uint8_t {
    None, SecondBlast, GuestBody, Removed, GuestRemoval, NoCapture, NeverTold, NotRun, BeforeEyes, SeenByNone, Stranger,
    Cancelled, Stands, Refused, BodyStands, CopyKept, NotFelt,
};
const char* Text(Fault fault);

struct Ruling {
    enum State : uint8_t { Open, Pass, Fail, Invalid };
    State       state = Open;
    Fault       fault = Fault::None;
    std::string text;  // what an Invalid lacked, or how a Pass came
};

// What the guest said in this leg.
struct Said {
    bool     ready = false, acted = false, cancelled = false, told = false, waited = false, skipped = false,
             bodyRan = false, ended = false, onMine = false, apart = false, looking = false, away = false,
             forged = false, have = false, walkedOff = false, copyTold = false, kept = false, echo = false,
             invalid = false;
    uint32_t why = 0, standM = 0, noStand = 0;  // the far impostor's look, or what refused every stand
};
void Hear(Said& said, Word w, uint32_t value);

struct LegRead {
    Leg      leg = Leg::Flare;
    Red      red = Red::None;
    Counts   base;                // this peer's counts at the leg's start
    ViewState view;
    uint32_t wire = 0;            // destroys the guest sent for the thing
    bool     awayPhase = false;   // the far impostor's second half
    bool     offMine = false;     // the mine stands with the guest walked off it
};
Ruling Judge(const LegRead& read, const Said& said);

// ---- what the host asks and watches before a ruling (self_end_drill.cpp) ----

struct Looks {
    int ended = 0;  // looks since the host's thing was gone
    int off = 0;    // looks in a row with the guest's puppet off the standing mine
};
void HostLooks(LegRead& read, const Said& said, Looks& looks);

// ---- the peers ----

void HostTick();        // self_end_drill_host.cpp: run and reds
void ResetHost();
// The guest's part of the impostor legs (self_end_drill_impostor.cpp).
void ImpostorGuestReset();
void ImpostorGuestBegin(Leg leg);        // walk 60 m from the host
void ImpostorGuestCopy(uint32_t eid);    // the impostor is laid beside the guest
void ImpostorGuestLookAway();
void ImpostorGuestTick();

void GuestTick();       // self_end_drill_guest.cpp: a client of run, reds or join_armed
void ResetGuest();
void AloneTick();       // self_end_drill_alone.cpp
void ResetAlone();
void ArmedHostTick();   // self_end_drill_armed.cpp
void ResetArmed();

}  // namespace coop::dev::self_end_drill::detail
