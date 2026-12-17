// coop/player/death_revive_screen.h (src-local) -- the screen half of coop/player/death_revive: what the death leaves
// on this machine's view, and the verbs that clear it. Every call is game thread only, except VerbsResolved.

#pragma once

namespace coop::death_revive::screen {

// The widget verbs the revive needs (RemoveFromParent, IsInViewport, SetVisibility), resolved once off the classes
// that declare them; asked every tick until both classes are listed. False while any is missing. The arm is gated on it.
bool ResolveVerbs();
bool VerbsResolved();  // the last answer, any thread

// Detach every black screen on the viewport; true once none is on it.
bool ClearBlackScreen();

// The damage indicator's four accumulators to 0; the largest left after the write, negative when the chain did not
// resolve. `outBefore` receives the largest before it.
float ClearDamageIndicator(float* outBefore = nullptr);

// The one latch the ending writes that nothing disposes of (dmg_full's visibility). Best-effort.
void ReconcileRunEndLatches();

// The death's blood-loss effect expired by its own tick: the live count before the write, -1 when it does not resolve.
float ExpireBloodLoss(float* outWorstTime = nullptr);

// What covers the view, logged; `armSecond` schedules a second reading 5 s later, which TickCensus logs when due.
void LogCensus(const char* when, bool armSecond);
void TickCensus();
void ResetCensus();

// One retry of the three screen artifacts; true when nothing is left.
bool TickCleanup();

}  // namespace coop::death_revive::screen
