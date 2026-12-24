// ue_wrap/core/game_thread.h -- work on the engine's game thread. UObject::ProcessEvent, and so
// reflection::CallFunction, must run there; a UFunction called from our own thread races the
// engine. The engine calls ProcessEvent constantly during play, always on the game thread, so a
// detour on it is a free per-call game-thread callback: it drains a posted-task queue (at an
// outermost dispatch only, so a task that calls CallFunction does not recurse the pump), fires the
// interceptors and observers, then forwards to the real ProcessEvent through the trampoline.
// Requires reflection::Resolve to have found ProcessEvent.

#pragma once

#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <functional>

namespace ue_wrap::game_thread {

using Task = std::function<void()>;

// Patch ProcessEvent behind a guard that forwards every dispatch until Install arms it. At the loader's
// call, on its thread, before any other hooker in the process runs (bootstrap/boot.cpp says why).
// Idempotent; false if ProcessEvent's signature does not match or the hook fails.
bool Patch();

// Arm the patched ProcessEvent: the dispatcher goes live. Idempotent; false if nothing was patched.
bool Install();

// Remove the hook. Posted tasks no longer run after this.
void Uninstall();

bool IsInstalled();

// Arm a transparent bypass for `ms` milliseconds (0 or less clears it). While armed the detour
// forwards straight to the engine, skipping the interceptors, the observers, the task pump, the
// diagnostics and the crash-firewall SEH; it expires on its own, with no thread to clear it. The
// flee from a dying world uses it: the menu transition's teardown of the gameplay world hangs
// when it dispatches EndPlay through our detour per dying actor. Lock-free.
void SetTransparentBypass(int ms);

// The condition-based variant: the bypass holds over the world teardown and lifts the instant
// ProcessEvent dispatches `resumeOnFunction`. For the death flee that is ui_menu_C::Tick, the
// first menu-widget tick, so the menu injection's observer runs on the first menu frame with no
// fixed-timer gap. `maxMs` is only a ceiling for a function that never dispatches; a null
// function behaves as SetTransparentBypass(maxMs). Lock-free.
void SetTransparentBypassUntil(void* resumeOnFunction, int maxMs);

// Whether a transparent bypass is armed and not yet past its deadline. Read-only and lock-free, from
// any thread; the bypass clears itself only when the next dispatch notices the deadline, so this reads
// the deadline rather than the stored flag. While it holds, posted tasks do not run.
bool TransparentBypassActive();

// How many bypasses were armed in this process, of either kind. Any thread.
unsigned TransparentBypassesArmed();

// Queue `task` to run on the game thread at the next outermost ProcessEvent call -- one nested in no
// other, so before any Blueprint body runs -- outside a window where the world refuses spawns (an
// actor's construction, the world's teardown). A task posted while a body runs waits for that body
// to end, which during a world load is seconds. Thread-safe, returns at once, FIFO; a task may post
// further tasks, which run in the same drain.
void Post(Task task);

// What RunAndWait returns for a body that ended without an answer: it faulted or threw, and the pump
// absorbed that, or it returned without storing one; also its answer when called on the game thread.
inline constexpr int kTaskFaulted = -1;

// Post `body` to the game thread and wait until it has run, however long the thread stalls. The body
// stores a positive answer into its argument as its last act; a body that faults, throws or returns
// without one ends as kTaskFaulted, set by a guard whose destructor runs on the pump's own unwind (the
// build's asynchronous exceptions, which the pump's firewall already relies on). So the wait needs no
// bound: it cannot hang on a task that died, as an unbounded wait did, and it never returns while the
// task could still write the caller's state, as a bounded one did, so the body may hold references
// into the caller's frame. On the game thread it would wait on itself: it answers kTaskFaulted at once
// and says so for its first three such calls. Returns the body's answer or kTaskFaulted. Defined in
// game_thread_wait.cpp, so this header, which a third of the tree includes, carries no thread or clock.
int RunAndWait(std::function<void(std::atomic<int>&)> body);

// True if the caller is on the game thread (known once the detour has run at least once).
bool IsGameThread();

// True only if the caller is provably not the game thread: the thread id is known and differs.
// Distinct from `!IsGameThread()`, which is also true before the id is known and would
// false-positive at boot. The predicate ue_wrap/core/hot_path_guard.h fires on.
bool IsDefinitelyOffGameThread();

// Asked where a call the engine makes has matched one of our watches: true off the game thread, where the watcher
// must not run, since it reads our tables and the engine, and neither may be read there. The first such call of each
// function is said in the log by its name (an error when `mayCancel`: the game's own function then runs although a
// watcher might have refused it). `kind` is a literal. Any thread.
bool SkipOffThread(void* function, const char* kind, bool mayCancel);

// The boot check of the test above, on a made-up function: a watcher and a canceller run on this thread, stay silent on
// another, and run there once the test is switched off (so the check is known to see a watcher that runs). `nativeSeen`
// is ufunction_hook::SelftestCall, the same question asked of an after-native hook. Game thread.
bool RunOffThreadSelftest(int (*nativeSeen)(void* function));

// The one function the dispatcher runs before each drain's tasks, refusal window or not, under the
// tasks' own fault firewall: the object index's budgeted drain, so every task from the first after
// boot reads an index fed by the engine's notifications. Null clears it. Any thread; set at boot.
void SetPumpPrologue(void (*fn)());

// The number of tasks the dispatcher has run (diagnostics and the self-test).
unsigned long long TasksRun();

// The number of drains the dispatcher has begun. A task reads it to tell whether it runs in the same
// drain as an earlier one: every task posted while a drain runs is run by that drain. Game thread.
uint64_t DrainSerial();

// The UFunction whose outermost dispatch ran the last drain, null before the first. A comparison token: the function may
// have been unloaded since. Game thread.
void* LastDrainDispatch();

// While one stands, a dispatch runs no posted task: they stay queued for the first outermost dispatch after it. For a read made
// from native code between two dispatches, where a task run first would change what is read. Game thread; keep it short.
class DrainHold {
  public:
    DrainHold();
    ~DrainHold();
    DrainHold(const DrainHold&) = delete;
    DrainHold& operator=(const DrainHold&) = delete;
};

// The faults the detour's outer firewall has absorbed on the calling thread, for a drill that makes
// one dispatch fault and reads the delta around it.
uint32_t AbsorbedFaultsOnThisThread();

// The pre-dispatch interceptor: when ProcessEvent fires for `targetUFunction` the detour calls `cb(self, params)`,
// and a true return skips the original for this dispatch, replacing the UFunction's body; false runs it normally. A
// fixed-size table keyed on the (target, cb) pair, so several interceptors may target one UFunction, and any one
// returning true cancels. Used to substitute a body for specific objects (filtered on `self` inside cb): suppressing
// client-side NPC spawns, cancelling the client's weather schedulers. Per dispatch the cost is a Bloom rejection for
// a non-intercepted function and a count-bounded walk on a hit. Registration is an atomic store. The callback is
// asked on the game thread only (SkipOffThread). An interceptor may post tasks, which run at the next outermost
// dispatch; a UFunction it calls dispatches nested in the one it intercepts, and fires the interceptors again.
using UFunctionInterceptor = bool(*)(void* self, void* params);
// Capacity is registration-time only; the per-dispatch walk is count-bounded behind the Bloom
// reject, so headroom costs memory (16 bytes a slot), not hot-path time. A static census cannot
// size this: several call sites register in loops over tables, and a guard that cannot register
// fails in the direction of a mirror the authority still owns.
inline constexpr int kMaxInterceptors = 56;

// Register a pre-dispatch interceptor. False if the table is full or an argument is null.
// Several interceptors may target one UFunction, consulted in order until one returns true;
// re-registering the same pair is a no-op.
// It takes a row resolved to the target (ue_wrap/facts/function_row.h), which records whether it was
// taken; likewise the observers below. A row not resolved yet is refused with nothing recorded.
bool RegisterInterceptor(const facts::Resolved& target, UFunctionInterceptor cb);

// Remove the (target, cb) interceptor. A no-op if absent.
void UnregisterInterceptor(void* targetUFunction, UFunctionInterceptor cb);

// The observers are side-effect only: the original body always runs. A post-observer runs after
// the original, to read state the BP just wrote (what a physics handle just grabbed); a
// pre-observer runs before, to snapshot state the BP is about to clear (the grabbed component
// before a release). The table is keyed on the (target, cb) pair, so several subsystems can
// observe one UFunction and every cb fires; keyed on the target alone, a second registrant once
// silently replaced the first. The hot path walks the table bounded by the live count, with no
// allocation and no hashing, so the size costs memory only (two tables of 256 slots, 8 KB).
// Registration is an atomic store. The callback fires on the game thread only: a call from another
// thread passes without it (SkipOffThread).
using ProcessEventObserverFn = void(*)(void* self, void* function, void* params);
inline constexpr int kMaxObservers = 256;

// Register a post-dispatch or a pre-dispatch observer on a row's resolved function. False if the table
// is full or an argument is empty; any thread, before or after Install.
bool RegisterPostObserver(const facts::Resolved& target, ProcessEventObserverFn cb);
bool RegisterPreObserver(const facts::Resolved& target, ProcessEventObserverFn cb);

// Remove the (target, cb) observer from whichever table holds it; a co-registered observer on
// the same UFunction survives. A no-op if absent.
void UnregisterObservers(void* targetUFunction, ProcessEventObserverFn cb);

// Drop both observer tables. Called from Uninstall.
void ClearAllObservers();

// Every registered interceptor (kind 0), post-observer (1) and pre-observer (2), by target. For
// coop/dev/dependency_dump; any thread.
using RegistrationVisitor = void (*)(void* ctx, void* ufunction, int kind);
void DebugForEachRegistration(RegistrationVisitor visit, void* ctx);

// The perf instrumentation, driven by coop/dev/perf_probe. The detour is the hottest path in the
// program, so its counters are gated: the dispatch count costs one relaxed load when off, and the
// self-time samples one dispatch in 256, bracketing the detour body without the engine's own
// ProcessEvent. The getters return monotonic totals the probe diffs per second. Lock-free.
void SetPerfCounting(bool countDispatches, bool sampleSelfTime);
unsigned long long PeDispatchCountTotal();   // dispatches observed (all threads) since counting was armed
unsigned long long PeDispatchCountGTTotal(); // game-thread subset of the above
// The subset that originated in our code (reflection::CallFunction): real blueprint run on the
// game thread on our behalf, the share of the engine's script load we author.
unsigned long long PeDispatchCountCoopTotal();
unsigned long long PeSelfNsTotal();          // summed detour self-time (ns) over sampled dispatches
// The whole-detour totals. PeSelfNsTotal brackets the body from inside the impl, so the outer
// frame and the SEH frame are excluded by construction; these bracket the outer detour and
// record the engine's own ProcessEvent on the same sampled dispatches, so the true per-dispatch
// cost is (whole minus engine) over the sample count. Sampled 1 in 256 at top level only.
unsigned long long PeWholeNsTotal();         // outer-detour wall time (ns), sampled dispatches
unsigned long long PeEngineNsTotal();        // engine ProcessEvent (ns) within those samples
unsigned long long PeWholeSampleTotal();     // number of whole-detour samples taken
// The top-level dispatch count, the population the whole-detour samples come from and their
// only correct denominator: the all-dispatch count includes nested dispatches, whose time a
// top-level bracket already contains, so dividing by it inflates the result by the nesting
// factor. Counts only while self-timing is armed.
unsigned long long PeTopLevelCountTotal();
unsigned long long PeSelfSampleTotal();      // number of self-time samples taken
unsigned long long PeObserverBodyNsTotal();  // summed observer+interceptor cb-body time (ns)
unsigned long long PeObserverWorstNs();      // worst single cb-body call (ns)
void*              PeObserverWorstFn();       // the UFunction* of that worst call (resolve name via reflection)
int PostObserverCount();                     // live POST-observer slots (the per-dispatch walk length)
int PreObserverCount();                      // live PRE-observer slots
int InterceptorCount();                      // live interceptor slots

}  // namespace ue_wrap::game_thread
