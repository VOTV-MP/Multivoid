// ue_wrap/core/world_tick.cpp -- see ue_wrap/core/world_tick.h.

#include "ue_wrap/core/world_tick.h"

#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace ue_wrap::world_tick {
namespace {

// UWorld::Tick(ELevelTick, float): this in rcx, the tick type in edx, the delta in xmm2.
using TickFn = void(__fastcall*)(void* world, int tickType, float deltaSeconds);

// Written once, before the hook is enabled.
TickFn g_original = nullptr;

// One pair of slots. Atomic: a pair may be filled after the other one put the hook in.
struct Slots {
    std::atomic<BeforeFn> before{nullptr};
    std::atomic<AfterFn> after{nullptr};
    bool taken = false;  // filled once
};
Slots g_own;
Slots g_probe;

// A stack overflow passes on, as the ProcessEvent firewall passes it: the guard page is gone for the thread.
int Filter(unsigned long code) {
    return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER;
}

void SayFault(unsigned long code, const char* which) {
    static std::atomic<int> s_said{0};
    if (s_said.fetch_add(1, std::memory_order_relaxed) < 5)
        UE_LOGE("world_tick: the function %s the world's tick FAULTED (exception 0x%08lX)", which, code);
}

// SEH only, no C++ objects in this frame.
void CallSEH(void (*fn)(void*, float), void* world, float deltaSeconds, const char* which) {
    __try {
        fn(world, deltaSeconds);
    } __except (Filter(GetExceptionCode())) {
        SayFault(GetExceptionCode(), which);
    }
}

void Run(const std::atomic<BeforeFn>& slot, void* world, float deltaSeconds, const char* which) {
    if (BeforeFn const fn = slot.load(std::memory_order_acquire)) CallSEH(fn, world, deltaSeconds, which);
}

// The probe's pair is outermost, so it sees what the other pair did.
void __fastcall TickDetour(void* world, int tickType, float deltaSeconds) {
    Run(g_probe.before, world, deltaSeconds, "before");
    Run(g_own.before, world, deltaSeconds, "before");
    g_original(world, tickType, deltaSeconds);
    Run(g_own.after, world, deltaSeconds, "after");
    Run(g_probe.after, world, deltaSeconds, "after");
}

bool Hook() {
    const std::uintptr_t hit = ue_wrap::FindPattern(ue_wrap::profile::kSigWorldTickBody);
    const std::uintptr_t fn = hit ? ue_wrap::FunctionStart(hit) : 0;
    static constexpr std::uint8_t kEntry[] = {0x48, 0x8B, 0xC4};  // mov rax, rsp
    if (!fn || std::memcmp(reinterpret_cast<const void*>(fn), kEntry, sizeof kEntry) != 0) {
        UE_LOGE("world_tick: UWorld::Tick %s -- NOT detoured (sdk_profile.h kSigWorldTickBody)",
                !hit ? "was not found" : !fn ? "has no function start" : "does not begin 48 8B C4");
        return false;
    }
    // UE4SS may detour the same function, so the relay is the one that survives a second detour.
    if (!ue_wrap::hook::Install(reinterpret_cast<void*>(fn), reinterpret_cast<void*>(&TickDetour),
                                reinterpret_cast<void**>(&g_original), /*followJmpImmune=*/true)) {
        UE_LOGE("world_tick: the detour on UWorld::Tick@%p did not install", reinterpret_cast<void*>(fn));
        return false;
    }
    UE_LOGI("world_tick: detoured UWorld::Tick (%p)", reinterpret_cast<void*>(fn));
    return true;
}

// Fills `slots` once, then puts the hook in if no call did yet.
bool Fill(Slots& slots, BeforeFn before, AfterFn after) {
    if (!slots.taken) {
        slots.taken = true;
        slots.before.store(before, std::memory_order_release);
        slots.after.store(after, std::memory_order_release);
    }
    static const bool s_hooked = Hook();
    return s_hooked;
}

}  // namespace

bool Install(BeforeFn before, AfterFn after) { return Fill(g_own, before, after); }

bool SetProbe(BeforeFn before, AfterFn after) { return Fill(g_probe, before, after); }

}  // namespace ue_wrap::world_tick
