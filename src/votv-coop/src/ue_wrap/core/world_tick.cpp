// ue_wrap/core/world_tick.cpp -- see ue_wrap/core/world_tick.h.

#include "ue_wrap/core/world_tick.h"

#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/scan_ledger.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"
#include "ue_wrap/world/world_singleton.h"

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
bool g_patched = false;  // the loader's thread writes it, before any other reader is started

std::atomic<FrameFn>  g_frame{nullptr};  // null: not armed
std::atomic<BeforeFn> g_probeBefore{nullptr};
std::atomic<AfterFn>  g_probeAfter{nullptr};
thread_local bool     t_inTick = false;

// A stack overflow passes on, as the ProcessEvent firewall passes it: the guard page is gone for the thread.
int Filter(unsigned long code) {
    return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER;
}

void SayFault(unsigned long code, const char* which) {
    static std::atomic<int> s_said{0};
    if (s_said.fetch_add(1, std::memory_order_relaxed) < 5)
        UE_LOGE("world_tick: %s FAULTED (exception 0x%08lX)", which, code);
}

// SEH only, no C++ objects in these frames.
void CallSEH(FrameFn fn) {
    __try {
        fn();
    } __except (Filter(GetExceptionCode())) {
        SayFault(GetExceptionCode(), "the frame's function");
    }
}

void CallSEH(void (*fn)(void*, float), void* world, float deltaSeconds, const char* which) {
    __try {
        fn(world, deltaSeconds);
    } __except (Filter(GetExceptionCode())) {
        SayFault(GetExceptionCode(), which);
    }
}

// Whether `world` is the game's: the game instance's own GetWorld says which. No instance yet, or no world from it,
// counts as the game's, so the test can never keep the mod from starting.
bool IsGameWorld(void* world) {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    if (!gi) return true;
    using GetWorldFn = void* (*)(void*);
    auto* const vtbl = *reinterpret_cast<void***>(gi);
    auto const getWorld = reinterpret_cast<GetWorldFn>(vtbl[ue_wrap::profile::off::UObject_GetWorld_VtblOff / sizeof(void*)]);
    void* const own = getWorld(gi);
    return !own || own == world;
}

// The same test under the frame's guard: a fault in it counts as the game's world, so it can never keep the mod from
// starting. Said once.
bool IsGameWorldSEH(void* world) {
    __try {
        return IsGameWorld(world);
    } __except (Filter(GetExceptionCode())) {
        static std::atomic<bool> s_said{false};
        if (!s_said.exchange(true, std::memory_order_relaxed))
            UE_LOGE("world_tick: the test for the game's world FAULTED (exception 0x%08lX); the world counts as the game's",
                    GetExceptionCode());
        return true;
    }
}

struct InTickScope {
    InTickScope() { t_inTick = true; }
    ~InTickScope() { t_inTick = false; }
};

// The probe's pair is outermost, so it sees what the frame did.
void __fastcall TickDetour(void* world, int tickType, float deltaSeconds) {
    FrameFn const frame = g_frame.load(std::memory_order_acquire);
    if (!frame || t_inTick || !IsGameWorldSEH(world)) {
        g_original(world, tickType, deltaSeconds);
        return;
    }
    const InTickScope scope;
    if (BeforeFn const before = g_probeBefore.load(std::memory_order_acquire))
        CallSEH(before, world, deltaSeconds, "the probe's function before the tick");
    g_original(world, tickType, deltaSeconds);
    CallSEH(frame);
    if (AfterFn const after = g_probeAfter.load(std::memory_order_acquire))
        CallSEH(after, world, deltaSeconds, "the probe's function after the tick");
}

// The entry as another inline-hook engine may have left it before us: a jump, which MinHook relocates into our
// trampoline. Reads at most 13 bytes, all inside a function this long.
bool IsJump(const std::uint8_t* p) {
    if (p[0] == 0xE9 || p[0] == 0xEB) return true;                          // jmp rel32 / rel8
    if (p[0] == 0xFF && p[1] == 0x25) return true;                          // jmp [rip+x]
    if (p[0] == 0x48 && p[1] == 0xFF && p[2] == 0x25) return true;          // the same with a REX prefix
    if ((p[0] != 0x48 && p[0] != 0x49) || (p[1] & 0xF8) != 0xB8) return false;  // mov reg, imm64 ...
    const std::uint8_t jmpReg = static_cast<std::uint8_t>(0xE0 | (p[1] & 7));
    if (p[0] == 0x48) return p[10] == 0xFF && p[11] == jmpReg;              // ... jmp rax..rdi
    return p[10] == 0x41 && p[11] == 0xFF && p[12] == jmpReg;               // ... jmp r8..r15
}

bool IsOwnEntry(const std::uint8_t* p) {
    static constexpr std::uint8_t kEntry[] = {0x48, 0x8B, 0xC4};  // mov rax, rsp
    return std::memcmp(p, kEntry, sizeof kEntry) == 0;
}

// The selftest's detour, over a stub that begins with a jump to one that returns kStubAnswer.
constexpr int kStubAnswer = 0x4D56;
using StubFn = int (*)();
StubFn g_stubOriginal = nullptr;
int    g_stubSeen = 0;

int StubDetour() {
    ++g_stubSeen;
    return g_stubOriginal() + 1;
}

}  // namespace

bool Patch() {
    if (g_patched) return true;
    const std::uintptr_t hit = ue_wrap::FindPattern(ue_wrap::profile::kSigWorldTickBody);
    const std::uintptr_t fn = hit ? ue_wrap::FunctionStart(hit) : 0;
    ue_wrap::scan_ledger::Record(ue_wrap::scan_ledger::Scan::WorldTick, fn != 0);
    if (!fn) {
        UE_LOGE("world_tick: UWorld::Tick %s -- NOT detoured (sdk_profile.h kSigWorldTickBody)",
                !hit ? "was not found" : "has no function start");
        return false;
    }
    const auto* const entry = reinterpret_cast<const std::uint8_t*>(fn);
    const bool own = IsOwnEntry(entry);
    if (!own && !IsJump(entry)) {
        UE_LOGE("world_tick: UWorld::Tick@%p begins %02X %02X %02X %02X %02X, neither its own entry nor a jump -- "
                "NOT detoured", reinterpret_cast<void*>(fn), entry[0], entry[1], entry[2], entry[3], entry[4]);
        return false;
    }
    if (!ue_wrap::hook::Init()) return false;
    // UE4SS may detour the same function, so the relay is the one that survives a second detour.
    if (!ue_wrap::hook::Install(reinterpret_cast<void*>(fn), reinterpret_cast<void*>(&TickDetour),
                                reinterpret_cast<void**>(&g_original), /*followJmpImmune=*/true)) {
        UE_LOGE("world_tick: the detour on UWorld::Tick@%p did not install", reinterpret_cast<void*>(fn));
        return false;
    }
    g_patched = true;
    UE_LOGI("world_tick: patched UWorld::Tick (%p, %s entry); inert until armed", reinterpret_cast<void*>(fn),
            own ? "its own" : "another mod's jump at its");
    return true;
}

bool IsPatched() { return g_patched; }

bool Arm(FrameFn frame) {
    if (!g_patched || !frame) return false;
    g_frame.store(frame, std::memory_order_release);
    UE_LOGI("world_tick: armed; the mod's frame runs after the game world's tick");
    return true;
}

void Disarm() { g_frame.store(nullptr, std::memory_order_release); }

bool InTick() { return t_inTick; }

bool SetProbe(BeforeFn before, AfterFn after) {
    if (!g_patched) return false;
    if (!g_probeBefore.load(std::memory_order_relaxed) && !g_probeAfter.load(std::memory_order_relaxed)) {
        g_probeBefore.store(before, std::memory_order_release);
        g_probeAfter.store(after, std::memory_order_release);
    }
    return true;
}

bool RunSelftest() {
    // Three stubs of one page, each a jump to `answer` (mov eax, kStubAnswer; ret) in one of the forms Patch accepts.
    auto* const page = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!page || !ue_wrap::hook::Init()) {
        UE_LOGE("world_tick: selftest FAIL: no page or no hook engine");
        return false;
    }
    std::memset(page, 0xCC, 0x1000);
    std::uint8_t* const answer = page + 0x300;
    answer[0] = 0xB8;  // mov eax, imm32
    const std::int32_t value = kStubAnswer;
    std::memcpy(answer + 1, &value, sizeof value);
    answer[5] = 0xC3;  // ret
    const std::uint64_t dest = reinterpret_cast<std::uint64_t>(answer);

    std::uint8_t* const rel = page;  // E9 rel32
    rel[0] = 0xE9;
    const std::int32_t disp = static_cast<std::int32_t>(answer - (rel + 5));
    std::memcpy(rel + 1, &disp, sizeof disp);

    std::uint8_t* const indirect = page + 0x100;  // FF 25 00000000, the address after it
    indirect[0] = 0xFF;
    indirect[1] = 0x25;
    std::memset(indirect + 2, 0, 4);
    std::memcpy(indirect + 6, &dest, sizeof dest);

    std::uint8_t* const regJump = page + 0x200;  // mov rax, imm64; jmp rax
    regJump[0] = 0x48;
    regJump[1] = 0xB8;
    std::memcpy(regJump + 2, &dest, sizeof dest);
    regJump[10] = 0xFF;
    regJump[11] = 0xE0;
    ::FlushInstructionCache(::GetCurrentProcess(), page, 0x1000);

    int failed = 0;
    for (std::uint8_t* const stub : {rel, indirect, regJump}) {
        g_stubSeen = 0;
        int got = 0;
        const bool accepted = IsJump(stub) && !IsOwnEntry(stub);
        const bool hooked = accepted && ue_wrap::hook::Install(stub, reinterpret_cast<void*>(&StubDetour),
                                                               reinterpret_cast<void**>(&g_stubOriginal));
        if (hooked) {
            // Through a volatile pointer, so the call is made to the stub's address and not resolved away.
            StubFn volatile call = reinterpret_cast<StubFn>(stub);
            got = call();
            ue_wrap::hook::Disable(stub);
        }
        if (hooked && g_stubSeen == 1 && got == kStubAnswer + 1) continue;
        ++failed;
        UE_LOGE("world_tick: selftest FAIL on the jump %02X %02X: accepted=%d hooked=%d detour ran %d, answered 0x%X",
                stub[0], stub[1], accepted ? 1 : 0, hooked ? 1 : 0, g_stubSeen, got);
    }
    // The page stays: the trampolines point into it.
    if (!failed) UE_LOGI("world_tick: selftest ALL PASS (3 jump forms)");
    return failed == 0;
}

}  // namespace ue_wrap::world_tick
