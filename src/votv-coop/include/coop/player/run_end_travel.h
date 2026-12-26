// coop/player/run_end_travel.h -- the seam that decides which trip to the main menu is the game
// ending the run, refuses the ones nobody asked for, and judges a trip to another map.

// VOTV ends a run by travelling to the "menu" level, and dying is only one of the ways it gets
// there: a whole-cook census puts ONE caller under `UGameplayStatics::OpenLevel`
// (`mainGamemode_C::transition`), ONE under that (`lib_C::loadLevel`), and 25 call sites under
// THAT, nine of them bound for "menu" by a literal. Only the death chain sets `dead`, so an arm
// keyed on that flag let five in-world run-endings through and our layer ended the session for
// every peer. Nine and five are FLOORS: eight more sites pass a runtime level name, one of them a
// level-placed instance variable no cook census can read -- which is why the seam judges the name
// it is actually called with. Public account: `docs/players.md`; the verdicts are in the .cpp.

// Every one of those 26 sites is `EX_LocalVirtualFunction`, invisible to a ProcessEvent detour:
// the seam is a watch on `ue_wrap/core/script_gate`, the detour on the VM's own body loop, which
// sees the call with its arguments and can refuse it. Gameplay layer (principle 7) -- it reaches
// the engine only through the gate and reflection.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::player::run_end_travel {

// Register the watch on `lib_C::loadLevel` and cache the session the verdict tests and the leave
// stops. Idempotent; safe every tick. The watch is registered whatever the role: both peers end
// their own runs.
//
// A menu travel the watch lets through with a live session (the pause menu's own quit, or a
// run-ending it cannot answer with a revive) ends the session at the decision: the leave is
// posted as the watch's own task (net_pump::FleeAfterGameTravel), so the session stops
// before the menu world's start-up runs. registry_reaper's scan is the fallback for a menu
// arrival that did not pass here. A trip to a map, the one the session stands on included, follows
// the same order for a host alone (coop/net/host_alone), and is refused with anyone else in the session.
void Install(coop::net::Session* session);

// Publish the seam's readiness to the revive's arm while a session runs; the gate's name mint is
// Install's. Game thread.
void Tick();

// Reset the per-session latches and counters.
void OnSessionStart();

// The one line a host alone is owed after his trip, said once the next world's player stands; a flag read when
// nothing is owed. From the frame's tail, which runs with no session. Game thread.
void SayOwedLine();

// The cancelled travel is handed to `death_revive` by a push, not a poll: this lane knows the
// author and the instant, the revive owns the pending state it already had, and one direction of
// include keeps the two modules acyclic. `death_revive` never names this header.

// Why a menu-bound travel was allowed, or that it was not. One enum so the verdict has a name in
// a log line and in a drill instead of a boolean nobody can attribute. Named Judgement rather
// than Verdict because the gate's own `script_gate::Verdict` sits beside it at every call site.
enum class Judgement : uint8_t {
    RunNoSession,    // solo, or a session that is not running: never our business
    RunPlayerAsked,  // the author is the pause menu: they asked to leave
    RunNoRevive,     // we cannot answer it, so we must not refuse it
    Cancel,          // the game is ending the run and nobody asked
};

// The same classification the seam runs, with no side effect, for the drill: it must be possible
// to assert BOTH directions of the discriminator without actually travelling to the menu, and a
// second copy of the decision in the test would be the thing most likely to drift. `author` is
// what a `loadLevel("menu", ...)` call would pass as `__WorldContext`. Game thread.
Judgement JudgeMenuTravel(void* author);

// Diagnostics for the acceptance instrument. `seen` counts every `loadLevel` the gate reached,
// `menuSeen` those bound for the menu, `cancelled` those refused: a quiet seam and an absent one
// read the same in `cancelled` alone, which is what made the field log ambiguous in the first
// place.
bool WatchInstalled();
unsigned long long TravelsSeen();
unsigned long long MenuTravelsSeen();
unsigned long long TravelsCancelled();

// How many times this process said the closed-server line, and the line as said, in the player's language. Game
// thread.
unsigned ClosedServerLinesSaid();
const char* ClosedServerLine();
// The line a player whose trip was refused is told, in their language. Game thread.
const char* ClosedWayLine();

}  // namespace coop::player::run_end_travel
