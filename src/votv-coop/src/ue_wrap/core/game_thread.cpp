// ue_wrap/core/game_thread.cpp -- the dispatcher services: the observer and interceptor
// registries (with their Bloom presence probes), the posted-task queue and the mod's frame,
// which runs it (RunFrame, on the world's tick). The interposition mechanism itself
// (the hook install, the detour body, the bypass, the SEH firewalls, the depth probe, the perf
// instrumentation) lives in pe_detour.cpp; the private seam is game_thread_detail.h, whose
// inline fast rejects mean only matched dispatches or a backlog of a share cross the file
// boundary.

#include "ue_wrap/core/game_thread.h"

#include "game_thread_detail.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/walk_census.h"
#include "ue_wrap/core/world_tick.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace ue_wrap::game_thread {

// Shared hot-path state, read inline by pe_detour.cpp through the detail header.
namespace detail {
std::atomic<uint64_t> g_postBloom[kBloomWords]{};
std::atomic<uint64_t> g_preBloom[kBloomWords]{};
std::atomic<uint64_t> g_intcBloom[kBloomWords]{};
std::atomic<int> g_interceptorActive{0};
std::atomic<int> g_postObserverActive{0};
std::atomic<int> g_preObserverActive{0};
// The object index's backlog (NoteIndexBacklog). The detour runs on every game-thread
// ProcessEvent dispatch (about 85k per second, measured), so its test of it is one relaxed load:
// a playing frame never holds a share, a level load many.
IndexBacklog g_indexBacklog;
}  // namespace detail

namespace {

namespace D = detail;

std::atomic<unsigned long long> g_frameSerial{0};
uint64_t g_drainSerial = 0;   // game thread only
std::atomic<void (*)()> g_frameCallback{nullptr};
std::atomic<bool>       g_loadShareOff{false};

inline void BloomAdd(std::atomic<uint64_t>* bloom, void* fn) {
    if (!fn) return;
    const unsigned b = D::BloomBit(fn);
    bloom[b >> 6].fetch_or(1ull << (b & 63), std::memory_order_release);
}
inline void BloomClear(std::atomic<uint64_t>* bloom) {
    for (int i = 0; i < D::kBloomWords; ++i) bloom[i].store(0, std::memory_order_release);
}

// A registration the engine's calls can never fire, said as it takes its slot: AActor::ProcessEvent
// returns before UObject::ProcessEvent, where the detour sits, for a function that is neither native
// nor carries script. So a Blueprint event an actor class declares and does not implement is never
// dispatched to the detour by the engine, and a subclass that implements it dispatches its own function
// instead (an observer on Actor.ReceiveEndPlay saw none against 1188 K2_DestroyActor on a host). Only a
// reflected call of ours, which enters UObject::ProcessEvent directly, reaches it. A class other than an
// actor reaches the detour either way.
void WarnIfNeverDispatched(void* targetFn, const char* kind) {
    namespace P = ue_wrap::profile;
    const auto* fn = static_cast<const uint8_t*>(targetFn);
    if (*reinterpret_cast<const uint32_t*>(fn + P::off::UFunction_FunctionFlags) & P::off::FUNC_Native) return;
    if (*reinterpret_cast<const int32_t*>(fn + P::off::UStruct_ScriptNum) > 0) return;
    static void* s_actor = nullptr;
    if (!s_actor) s_actor = reflection::FindClass(P::name::ActorClass);
    void* const owner = reflection::OuterOf(targetFn);
    if (!s_actor || !owner || !reflection::IsDescendantOfAny(owner, &s_actor, 1)) return;
    UE_LOGW("game_thread: the %s on %ls.%ls (%p) can never fire on the engine's calls -- an actor's "
            "Blueprint event with no script never reaches ProcessEvent from the engine; watch the "
            "implementing class's own function or the engine's native seam", kind, reflection::ToString(reflection::NameOf(owner)).c_str(),
            reflection::ToString(reflection::NameOf(targetFn)).c_str(), targetFn);
}

// The multi-slot pre-dispatch interceptor table, the same atomic-slot shape as the observer
// tables; a null target is a free slot. The detour walks the table on each dispatch, and the
// first callback returning true cancels the original.
struct InterceptorSlot {
    std::atomic<void*> targetFn{nullptr};
    std::atomic<UFunctionInterceptor> cb{nullptr};
};
InterceptorSlot g_interceptors[kMaxInterceptors];

// The per-table count of populated slots, so the detour walk can early-terminate after finding
// every live entry instead of walking every slot per dispatch: at around a hundred thousand
// dispatches per second the 128-slot observer table cost 128 atomic loads per dispatch with a
// few dozen observers registered. The count is a release store sequenced after the target
// slot store, so the detour's acquire load of the count fences any race with a registration:
// if it sees the new count, it sees the new slot.

bool SetInterceptorSlot(void* targetFn, UFunctionInterceptor cb) {
    if (!targetFn || !cb) return false;
    // Keyed by the (target, cb) pair, the same multi-registrant invariant as the observer slots:
    // every slot matching the function is consulted and the first callback returning true stops,
    // so two interceptors on one UFunction coexist instead of the later silently overwriting the
    // earlier. The first pass is an idempotent re-register of the exact pair.
    for (int i = 0; i < kMaxInterceptors; ++i) {
        if (g_interceptors[i].targetFn.load(std::memory_order_relaxed) == targetFn &&
            g_interceptors[i].cb.load(std::memory_order_relaxed) == cb) {
            return true;
        }
    }
    // The second pass takes the first empty slot. The active count is bumped after the slot
    // store, so the detour's count-bounded walk sees the new entry.
    for (int i = 0; i < kMaxInterceptors; ++i) {
        if (g_interceptors[i].targetFn.load(std::memory_order_relaxed) == nullptr) {
            g_interceptors[i].cb.store(cb, std::memory_order_relaxed);
            g_interceptors[i].targetFn.store(targetFn, std::memory_order_release);
            D::g_interceptorActive.fetch_add(1, std::memory_order_release);
            BloomAdd(D::g_intcBloom, targetFn);  // O(1) presence probe
            WarnIfNeverDispatched(targetFn, "interceptor");
            return true;
        }
    }
    return false;  // table full
}

void ClearInterceptorSlot(void* targetFn, UFunctionInterceptor cb) {
    for (int i = 0; i < kMaxInterceptors; ++i) {
        if (g_interceptors[i].targetFn.load(std::memory_order_relaxed) == targetFn &&
            g_interceptors[i].cb.load(std::memory_order_relaxed) == cb) {
            g_interceptors[i].targetFn.store(nullptr, std::memory_order_release);
            g_interceptors[i].cb.store(nullptr, std::memory_order_relaxed);
            D::g_interceptorActive.fetch_sub(1, std::memory_order_release);
        }
    }
}

// The POST and PRE observer tables, fixed size, no allocation. An entry is a UFunction and a
// callback; a null function is a free slot. A registration stores the callback first, then the
// function pointer with release ordering; the detour loads the function pointer with acquire,
// then the callback relaxed (the interceptor slots follow the same pattern). The fixed size
// keeps the detour loop bounded.
struct ObserverSlot {
    std::atomic<void*> targetFn{nullptr};
    std::atomic<ProcessEventObserverFn> cb{nullptr};
};
ObserverSlot g_postObservers[kMaxObservers];
ObserverSlot g_preObservers[kMaxObservers];

// Add the (target, cb) pair to the table; false if the table is full. Several subsystems
// legitimately observe the same UFunction: more than one lane observes the deferred spawn, and
// the NPC and prop lifecycles both observe the actor destroy. Keyed on the target alone, the
// second registrant silently overwrote the first's callback and one of the two never fired
// (the host's NPC actor bind was clobbered and the destroy sync went dead). The firing walks
// every slot whose target matches, so each pair owns a slot and all of them run. The active
// counter is bumped only when an empty slot is populated; an exact re-register is an
// idempotent no-op.
bool SetObserverSlot(ObserverSlot table[], std::atomic<int>& activeCounter,
                     std::atomic<uint64_t>* bloom, void* targetFn, ProcessEventObserverFn cb) {
    if (!targetFn || !cb) return false;
    // The first pass: an idempotent re-register, a slot already holding this exact pair is a
    // no-op. Registration is serialised on the game thread, so the relaxed loads race only with
    // the detour reader, which the release store of the target below fences.
    for (int i = 0; i < kMaxObservers; ++i) {
        if (table[i].targetFn.load(std::memory_order_relaxed) == targetFn &&
            table[i].cb.load(std::memory_order_relaxed) == cb) {
            return true;
        }
    }
    // The second pass takes the first empty slot.
    for (int i = 0; i < kMaxObservers; ++i) {
        if (table[i].targetFn.load(std::memory_order_relaxed) == nullptr) {
            table[i].cb.store(cb, std::memory_order_relaxed);
            table[i].targetFn.store(targetFn, std::memory_order_release);
            activeCounter.fetch_add(1, std::memory_order_release);
            BloomAdd(bloom, targetFn);  // O(1) presence probe
            WarnIfNeverDispatched(targetFn, "observer");
            return true;
        }
    }
    return false;  // table full
}

// Clear the slot matching the (target, cb) pair; callback-specific, so unregistering one
// subsystem's observer does not clear a co-registered observer on the same UFunction.
// Decrements the active counter once per slot actually cleared.
void ClearObserverSlot(ObserverSlot table[], std::atomic<int>& activeCounter,
                       void* targetFn, ProcessEventObserverFn cb) {
    for (int i = 0; i < kMaxObservers; ++i) {
        if (table[i].targetFn.load(std::memory_order_relaxed) == targetFn &&
            table[i].cb.load(std::memory_order_relaxed) == cb) {
            table[i].targetFn.store(nullptr, std::memory_order_release);
            table[i].cb.store(nullptr, std::memory_order_relaxed);
            activeCounter.fetch_sub(1, std::memory_order_release);
        }
    }
}

// The functions whose watchers were passed over off the game thread (SkipOffThread), each said once; full, the rest pass
// unsaid. The selftest's made-up function stands in no line, and its switch lets that function's watchers run anywhere.
std::atomic<void*> g_offThreadSeen[64]{};
std::atomic<bool>  g_offThreadTestOff{false};
alignas(16) uint8_t g_selftestFn[0x200]{};

void SayOffThread(void* function, ue_wrap::reflection::SlotId index, const char* kind, bool mayCancel) {
    const std::wstring name =
        reflection::IsLiveAt(function, index) ? reflection::ToString(reflection::NameOf(function)) : L"<gone>";
    if (mayCancel)
        UE_LOGE("game_thread: '%ls' was called off the game thread; its %s was not asked and the game's function ran", name.c_str(), kind);
    else
        UE_LOGW("game_thread: '%ls' was called off the game thread; its %s watcher did not run", name.c_str(), kind);
}

// The posted-task queue. A task is pulled out under the lock, then run unlocked, so a task
// may post without deadlocking.
std::mutex g_queueMutex;
std::deque<Task> g_queue;

// The index's share (SetPumpPrologue).
std::atomic<void (*)()> g_pumpPrologue{nullptr};

// Runs one of the frame's steps under the tasks' firewall and times it: a step over 10 ms is named,
// as the session's tick names its own. `faults` counts this step's, said for the first three and then
// every thousandth: a fault that repeats every frame would otherwise print sixty lines a second.
void RunStep(void (*fn)(), const char* what, unsigned long long& faults) {
    const auto t0 = std::chrono::steady_clock::now();
    D::LastTaskFault() = {};
    if (D::RunTaskSEH(Task(fn)) != 0 && (++faults <= 3 || faults % 1000 == 0)) {
        const D::TaskFaultInfo& f = D::LastTaskFault();
        UE_LOGE("game_thread: %s FAULT #%llu code=0x%08lX ip=%p [%s] access=%p; the frame goes on", what, faults,
                f.code, f.faultingIP, D::FormatModuleRva(f.faultingIP), f.accessAddr);
    }
    const long long ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    if (ms >= 10) UE_LOGI("[HITCH-SRC] %s = %lld ms (OUR code caused this frame's cost)", what, ms);
}

void RunIndexShare() {
    static unsigned long long s_faults = 0;  // game thread only
    if (void (*fn)() = g_pumpPrologue.load(std::memory_order_acquire)) RunStep(fn, "the object index's share", s_faults);
}

void Pump() {
    for (;;) {
        Task task;
        {
            std::lock_guard<std::mutex> lk(g_queueMutex);
            if (g_queue.empty()) return;
            task = std::move(g_queue.front());
            g_queue.pop_front();
        }
        // The mod is compiled with asynchronous exceptions, so a structured exception (an access
        // violation, a divide by zero) raised inside a task is both caught by the SEH wrapper and
        // unwinds C++ destructors on the way out, so any lock guard the task held is released.
        // Load-bearing: posted tasks run gameplay and reflection work that can fault on a stale
        // engine pointer (a connect-edge snapshot reading a collected actor), and a fault that
        // propagated without destructors leaked the element Registry mutex locked, a permanent
        // game-thread freeze. The SEH wrapper's filter captures the faulting
        // IP and the access address before the unwind, so an absorbed fault names its own site. The
        // pump loop continues either way, so one faulting task never stops the others or wedges the
        // tick.
        D::LastTaskFault() = {};
        if (D::RunTaskSEH(task) != 0) {
            constexpr unsigned long kCppExceptionCode = 0xE06D7363u;  // MSVC C++ throw
            const D::TaskFaultInfo& f = D::LastTaskFault();
            if (f.code == kCppExceptionCode) {
                UE_LOGE("game_thread: posted task threw a C++ exception at ip=%p [%s]; "
                        "skipped, pump continues",
                        f.faultingIP, D::FormatModuleRva(f.faultingIP));
            } else {
                UE_LOGE("game_thread: posted task FAULT code=0x%08lX ip=%p [%s] access=%p; "
                        "skipped, pump continues",
                        f.code, f.faultingIP, D::FormatModuleRva(f.faultingIP), f.accessAddr);
            }
        }
    }
}

}  // namespace

// The detail cold halves, called by pe_detour.cpp past the inline fast rejects.

namespace detail {

// True if any interceptor for the function returns true. The acquire load on the function
// pointer pairs with the release store in the registration (no torn target-and-callback pair
// on weakly ordered ISAs; on x86-64 acquire is free, and the ordering matters for an ARM
// port). The walk is count-bounded: the active count is loaded once at the top and the loop
// ends when every live entry was found, so an N-entry table pays N loads instead of the table
// size. The empty-table and Bloom rejects already ran inline in the detour.
bool FireInterceptorsMatched(void* self, void* function, void* params) {
    // The thread is asked once a slot has matched, so a call nobody watches pays nothing for it.
    const int active = g_interceptorActive.load(std::memory_order_acquire);
    int found = 0;
    for (int i = 0; i < kMaxInterceptors && found < active; ++i) {
        void* tgt = g_interceptors[i].targetFn.load(std::memory_order_acquire);
        if (!tgt) continue;
        ++found;
        if (tgt != function) continue;
        if (SkipOffThread(function, "interceptor", /*mayCancel=*/true)) return false;
        UFunctionInterceptor cb = g_interceptors[i].cb.load(std::memory_order_relaxed);
        if (cb && SafeCallInterceptor(cb, self, params, function)) return true;
    }
    return false;
}

// Fire every observer in the selected table whose target matches the function, each through
// the SEH wrapper, so a fault in one callback is logged and absorbed instead of taking down
// the engine. The walk is count-bounded like the interceptors'.
void FireObserversMatched(bool post, void* self, void* function, void* params) {
    const ObserverSlot* table = post ? g_postObservers : g_preObservers;
    const std::atomic<int>& activeCounter = post ? g_postObserverActive : g_preObserverActive;
    const char* phase = post ? "POST" : "PRE";
    const int active = activeCounter.load(std::memory_order_acquire);
    int found = 0;
    for (int i = 0; i < kMaxObservers && found < active; ++i) {
        void* tgt = table[i].targetFn.load(std::memory_order_acquire);
        if (!tgt) continue;
        ++found;
        if (tgt != function) continue;
        if (SkipOffThread(function, phase, /*mayCancel=*/false)) return;
        ProcessEventObserverFn cb = table[i].cb.load(std::memory_order_relaxed);
        if (cb) SafeCallObserver(cb, self, function, params, phase);
    }
}

bool TakeIndexShareAtLoad() {
    // Never inside our own calls, whose nested dispatches would run the index's listeners between a
    // deferred spawn of ours and its finish, and never inside a frame.
    if (g_loadShareOff.load(std::memory_order_relaxed) || reflection::InCoopDispatch() || world_tick::InTick())
        return false;
    RunIndexShare();
    return true;
}

void ClearAllInterceptors() {
    for (int i = 0; i < kMaxInterceptors; ++i) {
        g_interceptors[i].targetFn.store(nullptr, std::memory_order_release);
        g_interceptors[i].cb.store(nullptr, std::memory_order_relaxed);
    }
    g_interceptorActive.store(0, std::memory_order_release);
    BloomClear(g_intcBloom);
}

}  // namespace detail

// The public API owned by this file.

void SetPumpPrologue(void (*fn)()) { g_pumpPrologue.store(fn, std::memory_order_release); }

void NoteIndexBacklog(int events) { D::g_indexBacklog.events.fetch_add(events, std::memory_order_relaxed); }

void SetLoadShareOff() { g_loadShareOff.store(true, std::memory_order_relaxed); }

void Post(Task task) {
    if (!task) return;
    std::lock_guard<std::mutex> lk(g_queueMutex);
    g_queue.push_back(std::move(task));
}

void SetFrameCallback(void (*fn)()) { g_frameCallback.store(fn, std::memory_order_release); }

void RunFrame() {
    g_frameSerial.fetch_add(1, std::memory_order_relaxed);
    if (TransparentBypassActive()) return;
    ++g_drainSerial;
    // The frame's own duration, on the same marker and threshold the session's tick uses. The session
    // tick is one of its steps, so this is the OUTER bracket and encloses it: read the pair as
    // total-and-part, never as two costs to add. The line also names the finders' walks of the object
    // array inside the frame (walk_census): such a walk is a stall no other marker can tell.
    walk_census::BeginFrame();
    const auto t0 = std::chrono::steady_clock::now();
    RunIndexShare();
    Pump();
    if (void (*fn)() = g_frameCallback.load(std::memory_order_acquire)) {
        static unsigned long long s_faults = 0;
        RunStep(fn, "the frame callback", s_faults);
    }
    Pump();
    const long long ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    if (ms >= 10) {
        const walk_census::FrameWalks w = walk_census::ThisFramesWalks();
        UE_LOGI("[HITCH-SRC] the mod's frame = %lld ms (OUR code caused this frame's cost); %d finder walks took "
                "%lld ms, the most from %s (%d, %lld ms)", ms, w.walks, w.us / 1000,
                w.topSite ? D::FormatModuleRva(w.topSite) : "nobody", w.topWalks, w.topUs / 1000);
    }
}

bool IsGameThread() {
    const unsigned long gt = D::g_gameThreadId.load(std::memory_order_relaxed);
    return gt != 0 && gt == ::GetCurrentThreadId();
}

bool SkipOffThread(void* function, const char* kind, bool mayCancel) {
    if (IsGameThread()) return false;
    if (function == g_selftestFn && g_offThreadTestOff.load(std::memory_order_relaxed)) return false;
    // Said once a function: the first caller takes the slot, and the game thread reads the name.
    for (auto& slot : g_offThreadSeen) {
        void* seen = slot.load(std::memory_order_relaxed);
        if (seen == nullptr && slot.compare_exchange_strong(seen, function, std::memory_order_relaxed)) {
            if (function != g_selftestFn) {
                // The line is said a frame later: the function's slot is read now, while it is being dispatched.
                const ue_wrap::reflection::SlotId index = reflection::SlotOf(function);
                Post([function, index, kind, mayCancel] { SayOffThread(function, index, kind, mayCancel); });
            }
            break;
        }
        if (seen == function) break;
    }
    return true;
}

bool RunOffThreadSelftest(int (*nativeSeen)(void* function)) {
    static int s_seen = 0, s_asked = 0;
    const ProcessEventObserverFn watch = [](void*, void*, void*) { ++s_seen; };
    const UFunctionInterceptor cancel = [](void*, void*) { ++s_asked; return true; };
    void* const fn = g_selftestFn;
    // A native function by its flags, which is all a registration reads of it.
    *reinterpret_cast<uint32_t*>(g_selftestFn + ue_wrap::profile::off::UFunction_FunctionFlags) = ue_wrap::profile::off::FUNC_Native;
    int failed = 0;
    auto round = [&](const char* where, int want, bool elsewhere) {
        s_seen = s_asked = 0;
        bool cancelled = false;
        int native = -1;
        auto call = [&] {
            cancelled = D::FireInterceptorsMatched(nullptr, fn, nullptr);
            D::FireObserversMatched(true, nullptr, fn, nullptr);
            native = nativeSeen(fn);
        };
        if (elsewhere) std::thread(call).join(); else call();
        if (s_seen == want && s_asked == want && native == want && cancelled == (want != 0)) return;
        ++failed;
        UE_LOGE("game_thread: off-thread selftest FAIL %s: watcher ran %d, canceller ran %d, after-native ran %d (want %d), "
                "cancelled=%d", where, s_seen, s_asked, native, want, cancelled ? 1 : 0);
    };
    if (!SetInterceptorSlot(fn, cancel) ||
        !SetObserverSlot(g_postObservers, D::g_postObserverActive, D::g_postBloom, fn, watch)) ++failed;
    round("on the game thread", 1, false);
    round("on another thread", 0, true);
    g_offThreadTestOff.store(true, std::memory_order_relaxed);
    round("on another thread with the test off", 1, true);
    g_offThreadTestOff.store(false, std::memory_order_relaxed);
    ClearInterceptorSlot(fn, cancel);
    ClearObserverSlot(g_postObservers, D::g_postObserverActive, fn, watch);
    if (!failed) UE_LOGI("game_thread: off-thread selftest ALL PASS (3 rounds)");
    return failed == 0;
}

unsigned long long FrameSerial() { return g_frameSerial.load(std::memory_order_relaxed); }

uint64_t DrainSerial() { return g_drainSerial; }

namespace {
// The tables' own entry points; the public forms take a resolved row (game_thread.h).
bool RegisterInterceptorFn(void* targetUFunction, UFunctionInterceptor cb) {
    return SetInterceptorSlot(targetUFunction, cb);
}

bool RegisterPostObserverFn(void* targetUFunction, ProcessEventObserverFn cb) {
    return SetObserverSlot(g_postObservers, D::g_postObserverActive, D::g_postBloom, targetUFunction, cb);
}

bool RegisterPreObserverFn(void* targetUFunction, ProcessEventObserverFn cb) {
    return SetObserverSlot(g_preObservers, D::g_preObserverActive, D::g_preBloom, targetUFunction, cb);
}
}  // namespace

void UnregisterInterceptor(void* targetUFunction, UFunctionInterceptor cb) {
    ClearInterceptorSlot(targetUFunction, cb);
}

void DebugForEachRegistration(RegistrationVisitor visit, void* ctx) {
    if (!visit) return;
    for (const InterceptorSlot& s : g_interceptors)
        if (void* t = s.targetFn.load(std::memory_order_acquire)) visit(ctx, t, 0);
    for (const ObserverSlot& s : g_postObservers)
        if (void* t = s.targetFn.load(std::memory_order_acquire)) visit(ctx, t, 1);
    for (const ObserverSlot& s : g_preObservers)
        if (void* t = s.targetFn.load(std::memory_order_acquire)) visit(ctx, t, 2);
}

bool RegisterInterceptor(const facts::Resolved& target, UFunctionInterceptor cb) {
    if (!target) return false;  // not resolved yet: nothing was asked, nothing is recorded
    const bool ok = RegisterInterceptorFn(target.Fn(), cb);
    target.Row()->NoteUse(facts::kUseInterceptor, ok);
    return ok;
}

bool RegisterPostObserver(const facts::Resolved& target, ProcessEventObserverFn cb) {
    if (!target) return false;
    const bool ok = RegisterPostObserverFn(target.Fn(), cb);
    target.Row()->NoteUse(facts::kUseObserver, ok);
    return ok;
}

bool RegisterPreObserver(const facts::Resolved& target, ProcessEventObserverFn cb) {
    if (!target) return false;
    const bool ok = RegisterPreObserverFn(target.Fn(), cb);
    target.Row()->NoteUse(facts::kUseObserver, ok);
    return ok;
}

void UnregisterObservers(void* targetUFunction, ProcessEventObserverFn cb) {
    if (!targetUFunction || !cb) return;
    // Callback-specific: clears only this observer's slot, leaving any co-registered observer on
    // the same UFunction intact. A given callback lives in exactly one of the two tables, so
    // probing both is harmless.
    ClearObserverSlot(g_postObservers, D::g_postObserverActive, targetUFunction, cb);
    ClearObserverSlot(g_preObservers, D::g_preObserverActive, targetUFunction, cb);
}

void ClearAllObservers() {
    for (int i = 0; i < kMaxObservers; ++i) {
        g_postObservers[i].targetFn.store(nullptr, std::memory_order_release);
        g_postObservers[i].cb.store(nullptr, std::memory_order_relaxed);
        g_preObservers[i].targetFn.store(nullptr, std::memory_order_release);
        g_preObservers[i].cb.store(nullptr, std::memory_order_relaxed);
    }
    D::g_postObserverActive.store(0, std::memory_order_release);
    D::g_preObserverActive.store(0, std::memory_order_release);
    BloomClear(D::g_postBloom);
    BloomClear(D::g_preBloom);
}

int PostObserverCount() { return D::g_postObserverActive.load(std::memory_order_relaxed); }
int PreObserverCount()  { return D::g_preObserverActive.load(std::memory_order_relaxed); }
int InterceptorCount()  { return D::g_interceptorActive.load(std::memory_order_relaxed); }

}  // namespace ue_wrap::game_thread
