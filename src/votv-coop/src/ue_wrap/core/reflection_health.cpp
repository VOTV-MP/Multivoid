// ue_wrap/core/reflection_health.cpp -- the boot's checks that reflection resolved against the running
// game, and the probe of UStruct::SuperStruct's offset. Declared in reflection.h.
#include "ue_wrap/core/reflection.h"

#include "ue_wrap/core/game_build.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::reflection {

namespace P = profile;

void DebugProbeSuperStructOffset() {
    void* actorCls = FindClass(L"Actor");
    void* objectCls = FindClass(L"Object");
    void* pawnCls = FindClass(L"Pawn");
    UE_LOGI("superstruct probe: Actor=%p Object=%p Pawn=%p", actorCls, objectCls, pawnCls);
    if (!actorCls || !objectCls) return;
    auto* base = reinterpret_cast<uint8_t*>(actorCls);
    for (size_t off = 0x28; off <= 0x80; off += 8) {
        void* q = *reinterpret_cast<void**>(base + off);
        if (q == objectCls) {
            UE_LOGI("  Actor[0x%02zx] == Object class -> SuperStruct offset = 0x%02zx", off, off);
        } else if (q == pawnCls && pawnCls) {
            UE_LOGI("  Actor[0x%02zx] == Pawn class (unexpected)", off);
        }
    }
}

namespace {

// Log the running exe and its engine version, and which game build it is: the first thing to check
// on a new release. The build itself is game_build's reading (its own line), not this file's size --
// one build measured three sizes.
void LogGameVersion() {
    wchar_t exe[MAX_PATH] = {};
    ::GetModuleFileNameW(::GetModuleHandleW(nullptr), exe, MAX_PATH);

    // The exe file version, which catches engine-version changes that shift offsets.
    unsigned ms = 0, ls = 0;
    DWORD dummy = 0;
    const DWORD vsz = ::GetFileVersionInfoSizeW(exe, &dummy);
    if (vsz) {
        std::vector<uint8_t> buf(vsz);
        if (::GetFileVersionInfoW(exe, 0, vsz, buf.data())) {
            VS_FIXEDFILEINFO* ffi = nullptr;
            UINT len = 0;
            if (::VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&ffi), &len) && ffi) {
                ms = ffi->dwFileVersionMS;
                ls = ffi->dwFileVersionLS;
            }
        }
    }

    UE_LOGI("target build: game=%s engine=%s", P::kTargetBuild, P::kTargetEngineVersion);
    UE_LOGI("running exe : %ls", exe);
    UE_LOGI("exe fileversion=%u.%u.%u.%u", ms >> 16, ms & 0xFFFF, ls >> 16, ls & 0xFFFF);
    game_build::Running();  // logs the build it reads, once
}

}  // namespace

int RunHealthCheck() {
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        if (ok) {
            UE_LOGI("  [ OK ] %s", what);
        } else {
            UE_LOGE("  [FAIL] %s", what);
            ++fails;
        }
    };

    UE_LOGI("---- SDK health check ----");
    LogGameVersion();

    // AOB resolution; each address and RVA is logged, so a bad signature is obvious.
    Resolve();
    const uintptr_t objArray = ObjectArrayAddress();
    const uintptr_t toString = FNameToStringAddr();
    const uintptr_t processEvent = ProcessEventAddr();
    uintptr_t base = 0;
    size_t imgSize = 0;
    MainModuleRange(base, imgSize);
    auto rva = [&](uintptr_t a) { return a ? a - base : 0; };
    UE_LOGI("resolve: GUObjectArray=%p (rva 0x%zx)", reinterpret_cast<void*>(objArray), rva(objArray));
    UE_LOGI("resolve: FName::ToString=%p (rva 0x%zx)", reinterpret_cast<void*>(toString), rva(toString));
    UE_LOGI("resolve: ProcessEvent=%p (rva 0x%zx)", reinterpret_cast<void*>(processEvent), rva(processEvent));
    check(objArray != 0, "GUObjectArray signature");
    check(toString != 0, "FName::ToString signature");
    check(processEvent != 0, "ProcessEvent signature");

    // The mod loads before the engine populates the object array, and nothing announces that moment. This is the one
    // poll that waits for the engine itself, every 50 ms: the array is ready when it holds the count the offsets
    // check below expects and the three base classes resolve. Once it holds that many objects and slot 1 still does
    // not name Object, the offsets or the name read are wrong for this build: the wait ends there and the round-trip
    // check below fails at once. The object index's listeners are registered only after this check proves the offsets
    // (boot.cpp writes into engine memory only then): that order is ours. The count does not say which classes have
    // their functions built (those checks run after the boot has waited for the engine object, RunFunctionCheck).
    int32_t n = 0;
    if (objArray && toString) {
        constexpr ULONGLONG kWaitMs = 60000;
        constexpr DWORD kPollMs = 50;
        const ULONGLONG t0 = ::GetTickCount64();
        bool haveObject = false, haveActor = false, haveWorld = false;
        for (;;) {
            n = NumObjects();
            if (n >= 10000) {
                void* const slot1 = ObjectAt(1);
                if (!slot1 || ToString(NameOf(slot1)) != L"Object") {
                    UE_LOGE("object array holds %d objects but slot 1 does not name Object -- a wrong build, not a late engine", n);
                    break;
                }
                haveObject = FindClass(L"Object") != nullptr;
                haveActor = FindClass(P::name::ActorClass) != nullptr;
                haveWorld = FindClass(P::name::WorldClass) != nullptr;
                if (haveObject && haveActor && haveWorld) {
                    UE_LOGI("object array ready after %llu ms, NumObjects()=%d",
                            static_cast<unsigned long long>(::GetTickCount64() - t0), n);
                    break;
                }
            }
            if (::GetTickCount64() - t0 >= kWaitMs) {
                UE_LOGE("object array not ready after %llu ms: NumObjects()=%d (needs 10000), Object=%d Actor=%d World=%d",
                        static_cast<unsigned long long>(::GetTickCount64() - t0), n, haveObject ? 1 : 0, haveActor ? 1 : 0,
                        haveWorld ? 1 : 0);
                break;
            }
            ::Sleep(kPollMs);
        }
    }
    n = NumObjects();
    UE_LOGI("NumObjects()=%d", n);
    check(n >= 10000, "object array populated (offsets sane)");

    // Functional validation: proves the signatures and offsets work, not only that an AOB matched
    // something.
    if (objArray && toString) {
        // Round-trip a known engine name; index 1 is the UObject class Object.
        const std::wstring objName = ToString(NameOf(ObjectAt(1)));
        UE_LOGI("name round-trip: object[1] = '%ls' (expect 'Object')", objName.c_str());
        check(objName == L"Object", "FName::ToString round-trip");

        void* clsObject = FindClass(L"Object");
        void* clsActor = FindClass(P::name::ActorClass);
        void* clsWorld = FindClass(P::name::WorldClass);
        check(clsObject != nullptr, "FindClass(Object)");
        check(clsActor != nullptr, "FindClass(Actor)");
        check(clsWorld != nullptr, "FindClass(World)");
    }

    // Gameplay-content signals, informational; absent at the menu.
    void* clsMainPlayer = FindClass(P::name::MainPlayerClass);
    UE_LOGI("content: %ls = %s (loads with the gameplay map; absent at menu)",
            P::name::MainPlayerClass, clsMainPlayer ? "present" : "not loaded");

    if (fails == 0) {
        UE_LOGI("==== HEALTH: PASS ====");
    } else {
        UE_LOGE("==== HEALTH: FAIL (%d issue(s)) -- sdk_profile.h likely needs "
                "re-derivation for this build ====", fails);
    }
    return fails;
}

int RunFunctionCheck() {
    void* clsActor = FindClass(P::name::ActorClass);
    void* fn = clsActor ? FindFunction(clsActor, P::name::SetActorLocationFn) : nullptr;
    UE_LOGI("FindFunction(Actor, %ls) = %p", P::name::SetActorLocationFn, fn);
    if (fn) {
        UE_LOGI("  [ OK ] FindFunction(Actor, K2_SetActorLocation)");
        return 0;
    }
    UE_LOGE("  [FAIL] FindFunction(Actor, K2_SetActorLocation)");
    return 1;
}

}  // namespace ue_wrap::reflection
