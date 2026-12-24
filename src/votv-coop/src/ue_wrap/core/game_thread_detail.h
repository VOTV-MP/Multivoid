// ue_wrap/core/game_thread_detail.h -- PRIVATE seam between the game_thread TUs. NOT public API:
// nothing outside src/ue_wrap/{game_thread,pe_detour,game_thread_id}.cpp may include this (subsystems use
// ue_wrap/core/game_thread.h).
//
// The two TUs split along one concept boundary. pe_detour.cpp is the INTERPOSITION MECHANISM: the
// MinHook install, the detour body, the transparent bypass, the SEH crash firewalls and
// absorbed-fault localization, the re-entrancy depth probe and the self-timing instrumentation.
// game_thread.cpp is the DISPATCHER SERVICES: the observer and interceptor registries with their
// Bloom presence probes, which the detour drives, and the posted-task queue, which the mod's
// frame runs.
//
// HOT-PATH CONTRACT: the detour fires on EVERY ProcessEvent dispatch, measured at 85-100k a second,
// so the split must add no per-dispatch cost. The fast REJECTS therefore stay inline in this
// header, reading extern atomics defined in game_thread.cpp -- the same loads a single TU would
// pay.

#pragma once

#include "ue_wrap/core/game_thread.h"

#include <atomic>
#include <cstdint>

namespace ue_wrap::game_thread::detail {

// ---- registry presence state (defined in game_thread.cpp) --------------------
// O(1) observer and interceptor presence probe: a per-table Bloom bitmask whose bits are only SET
// on register and never cleared on unregister, so a live registrant's bit is ALWAYS set and there
// are no false negatives; a stale bit is a harmless false positive that falls through to the
// count-bounded slot walk.
constexpr int kBloomWords = 64;  // 4096 bits; ~75 entries => ~2% false positive
constexpr unsigned kBloomBits = kBloomWords * 64u;
extern std::atomic<uint64_t> g_postBloom[kBloomWords];
extern std::atomic<uint64_t> g_preBloom[kBloomWords];
extern std::atomic<uint64_t> g_intcBloom[kBloomWords];
extern std::atomic<int> g_interceptorActive;
extern std::atomic<int> g_postObserverActive;
extern std::atomic<int> g_preObserverActive;

inline unsigned BloomBit(void* fn) {
    // UFunction pointers are >= 16-aligned; drop the dead low bits before masking.
    return static_cast<unsigned>((reinterpret_cast<uintptr_t>(fn) >> 4) & (kBloomBits - 1));
}
inline bool BloomMaybe(const std::atomic<uint64_t>* bloom, void* fn) {
    const unsigned b = BloomBit(fn);
    return (bloom[b >> 6].load(std::memory_order_acquire) & (1ull << (b & 63))) != 0;
}

// ---- the queue's and the index's state (defined in game_thread.cpp) ------------
// A cache line of its own: every object birth and death writes it, from any thread, and the detour's counts stay apart.
struct alignas(64) IndexBacklog {
    std::atomic<int> events{0};  // notifications not yet applied
    char restOfLine[64 - sizeof(std::atomic<int>)]{};
};
extern IndexBacklog g_indexBacklog;
extern std::atomic<unsigned long> g_gameThreadId;    // first-dispatch CAS records it (game_thread_id.cpp)

// ---- cold halves in game_thread.cpp (called only past the inline rejects) ----
// Count-bounded slot walks; fire every matching registrant via the SafeCall*
// SEH wrappers below. FireInterceptorsMatched returns true if any interceptor
// cancelled the original dispatch.
bool FireInterceptorsMatched(void* self, void* function, void* params);
void FireObserversMatched(bool post, void* self, void* function, void* params);
// The index's share inside a level load, where no frame runs: refused inside our own calls and
// inside a frame. Reached only from the outermost dispatch of the game thread with a backlog of a
// share. Returns true iff the share ran, which is when the detour drops its self-time sample.
bool TakeIndexShareAtLoad();
// Registry teardown for Uninstall() (ClearAllObservers is public API already).
void ClearAllInterceptors();

// ---- inline hot-path fast rejects (the same loads a single TU would pay) --------
// A registry probe is an active-count acquire load plus, on a count hit, one Bloom word, and only a
// MATCHED dispatch -- under 1% of them -- crosses the TU boundary into *Matched(). The share probe
// is one relaxed load of the backlog, and only a share of it at the outermost dispatch of the game
// thread crosses into TakeIndexShareAtLoad().
inline bool FireInterceptors(void* self, void* function, void* params) {
    const int active = g_interceptorActive.load(std::memory_order_acquire);
    if (active <= 0) return false;
    if (!BloomMaybe(g_intcBloom, function)) return false;  // O(1) reject
    return FireInterceptorsMatched(self, function, params);
}
inline void FirePreObservers(void* self, void* function, void* params) {
    const int active = g_preObserverActive.load(std::memory_order_acquire);
    if (active <= 0) return;
    if (!BloomMaybe(g_preBloom, function)) return;  // O(1) reject
    FireObserversMatched(false, self, function, params);
}
inline void FirePostObservers(void* self, void* function, void* params) {
    const int active = g_postObserverActive.load(std::memory_order_acquire);
    if (active <= 0) return;
    if (!BloomMaybe(g_postBloom, function)) return;  // O(1) reject
    FireObserversMatched(true, self, function, params);
}
// ---- SEH / absorbed-fault services in pe_detour.cpp ---------------------------
// The Pump() crash firewall and the per-callback wrappers live with the detour
// (one SEH concept, one owner); the pump + registry walks in game_thread.cpp
// call through these. See pe_detour.cpp for the full firewall rationale.
struct TaskFaultInfo {
    void*         faultingIP = nullptr;  // EXCEPTION_RECORD::ExceptionAddress
    void*         accessAddr = nullptr;  // ExceptionInformation[1] on an AV
    unsigned long code       = 0;        // 0xC0000005 == EXCEPTION_ACCESS_VIOLATION
};
// The current thread's last-absorbed-fault stash (filled by the SEH filters).
TaskFaultInfo& LastTaskFault();
// SEH-only task runner (no C++ destructors in its frame). 0 clean, 1 caught.
// STATUS_STACK_OVERFLOW is never absorbed (CONTINUE_SEARCH -- WER dumps at the
// recursion apex).
int RunTaskSEH(const Task& task);
// Resolve a faulting IP to "module+0xRVA" (thread-local buffer; C++ callers only).
const char* FormatModuleRva(void* ip);
// SEH-wrapped single-callback dispatchers (log + absorb an AV in one registrant
// instead of taking down the engine; time the cb body when perf counting is on).
bool SafeCallInterceptor(UFunctionInterceptor cb, void* self, void* params, void* function);
void SafeCallObserver(ProcessEventObserverFn cb, void* self, void* function, void* params,
                      const char* phase /* "PRE" or "POST" */);

}  // namespace ue_wrap::game_thread::detail
