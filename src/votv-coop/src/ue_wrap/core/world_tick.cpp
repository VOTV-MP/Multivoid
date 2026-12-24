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

// Written once by Install, before the hook is enabled.
TickFn g_original = nullptr;
BeforeFn g_before = nullptr;
AfterFn g_after = nullptr;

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

void __fastcall TickDetour(void* world, int tickType, float deltaSeconds) {
    if (g_before) CallSEH(g_before, world, deltaSeconds, "before");
    g_original(world, tickType, deltaSeconds);
    if (g_after) CallSEH(g_after, world, deltaSeconds, "after");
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

}  // namespace

bool Install(BeforeFn before, AfterFn after) {
    static bool s_tried = false;
    static bool s_ok = false;
    if (s_tried) return s_ok;
    s_tried = true;
    g_before = before;
    g_after = after;
    s_ok = Hook();
    return s_ok;
}

}  // namespace ue_wrap::world_tick
