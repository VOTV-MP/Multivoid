// ue_wrap/core/fname_utils.cpp -- see header.

#include "ue_wrap/core/fname_utils.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/call_decode.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/scan_ledger.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace ue_wrap::fname_utils {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;
namespace CD = ue_wrap::call_decode;
namespace SL = ue_wrap::scan_ledger;

namespace {

// ---- The native constructor: FName::FName(const WIDECHAR*, EFindName) --------------------------------------------------------
//
// Found by the code of a function the game already calls it from, not by a signature: Conv_StringToName's native body ends in
// `rdx = the string; r8d = 1 (FNAME_Add); call <the constructor>`, reached from the Blueprint-facing thunk directly or through
// one callee. The call-and-compare that decides the address is RE-UE4SS's (reference/RE-UE4SS/UE4SS/src/Signatures.cpp:178-190, MIT): construct
// "bCanBeDamaged" through the candidate and require that it names that string.

using Ctor = void(__fastcall*)(void* out, const wchar_t* s, int findType);
constexpr int kFNameAdd = 1;
constexpr size_t kCalleeBytes = 0x40;     // how far into each callee the call is looked for
constexpr size_t kMaxCallees = 64;
constexpr size_t kMaxTargets = 8;
// `mov r8d, 1; call rel32`: the FNAME_Add argument, then the call that takes it.
constexpr std::uint8_t kAddCall[] = {0x41, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xE8};
constexpr size_t kAddCallLen = sizeof(kAddCall) + 4;

std::atomic<std::uintptr_t> g_ctor{0};

struct Walk {
    std::uintptr_t text = 0;
    size_t         textSize = 0;
    std::uintptr_t firstSite = 0;     // the address of the first `41 B8 01 00 00 00` found
    int            sites = 0;
    std::uintptr_t target[kMaxTargets] = {};
    size_t         targets = 0;       // distinct, past any jump stub
};

// Every `41 B8 01 00 00 00 E8 rel32` in [code, code + size) whose call lands in .text.
void ScanForAddCall(std::uintptr_t code, size_t size, Walk& w) {
    std::uint8_t bytes[0x400];
    if (size > sizeof(bytes)) size = sizeof(bytes);
    if (size < kAddCallLen || !SafeReadBytes(reinterpret_cast<const void*>(code), bytes, size)) return;
    for (size_t i = 0; i + kAddCallLen <= size; ++i) {
        if (std::memcmp(bytes + i, kAddCall, sizeof(kAddCall)) != 0) continue;
        std::int32_t rel;
        std::memcpy(&rel, bytes + i + sizeof(kAddCall), sizeof(rel));
        const std::uintptr_t t = CD::FollowStub(code + i + kAddCallLen + static_cast<std::intptr_t>(rel));
        if (t < w.text || t >= w.text + w.textSize) continue;
        ++w.sites;
        if (!w.firstSite) w.firstSite = code + i;
        bool seen = false;
        for (size_t k = 0; k < w.targets && !seen; ++k) seen = w.target[k] == t;
        if (!seen && w.targets < kMaxTargets) w.target[w.targets++] = t;
    }
}

// The end of the function that begins at `fn`, from the exception directory: where its `ret` is, without reading the code for one.
bool FunctionEnd(std::uintptr_t fn, std::uintptr_t& end) {
    DWORD64 imageBase = 0;
    const RUNTIME_FUNCTION* rf = ::RtlLookupFunctionEntry(fn, &imageBase, nullptr);
    if (!rf || imageBase + rf->BeginAddress != fn) return false;
    end = static_cast<std::uintptr_t>(imageBase + rf->EndAddress);
    return true;
}

// An SEH-only frame: no C++ object is in scope, so the __try is legal.
bool CallCtor(std::uintptr_t fn, void* out, const wchar_t* s, unsigned long* code) {
    __try {
        reinterpret_cast<Ctor>(fn)(out, s, kFNameAdd);
        return true;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The constructor into a buffer of 64 bytes filled with 0xCD: a function that writes past the eight bytes of an FName, or none,
// does not pass.
bool Mint(std::uintptr_t fn, const wchar_t* s, R::FName& result, unsigned long* code) {
    alignas(16) std::uint8_t out[64];
    std::memset(out, 0xCD, sizeof(out));
    *code = 0;
    if (!CallCtor(fn, out, s, code)) return false;
    std::memcpy(&result, out, sizeof(result));
    for (size_t i = sizeof(result); i < sizeof(out); ++i)
        if (out[i] != 0xCD) {
            *code = 0xFFFFFFFFul;
            return false;
        }
    return true;
}

// The boot selftest, on the candidate: "None" is index 0, a name the engine has round-trips through FName::ToString, and a name
// no one has made gives one index twice. Logs "fname_utils selftest: ALL PASS (<n> checks)" or one FAIL line per check.
bool Selftest(std::uintptr_t fn) {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("fname_utils selftest FAIL: %s", what);
        }
    };
    unsigned long code = 0;
    R::FName none{-1, -1}, known{-1, -1}, a{-1, -1}, b{-1, -1};
    ok(Mint(fn, L"None", none, &code), "the constructor runs on \"None\"");
    ok(none.ComparisonIndex == 0 && none.Number == 0, "\"None\" is index 0, number 0");
    ok(Mint(fn, L"bCanBeDamaged", known, &code), "the constructor runs on \"bCanBeDamaged\"");
    ok(known.ComparisonIndex > 0 && R::NameEquals(known, L"bCanBeDamaged"), "\"bCanBeDamaged\" round-trips through FName::ToString");
    ok(Mint(fn, L"MvFNameSelftestNewName", a, &code) && Mint(fn, L"MvFNameSelftestNewName", b, &code),
       "the constructor runs twice on a name nobody has made");
    ok(a.ComparisonIndex > 0 && a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number,
       "a new name gives one index twice");
    ok(R::NameEquals(a, L"MvFNameSelftestNewName"), "the new name round-trips through FName::ToString");
    if (failed == 0) UE_LOGI("fname_utils selftest: ALL PASS (%d checks)", checks);
    return failed == 0;
}

// The one constructor, or 0 and a line saying why; `thunk` and `w` report the walk.
std::uintptr_t WalkForCtor(Walk& w, std::uintptr_t& thunk) {
    void* cdo = R::FindClassDefaultObject(P::name::KismetStringLibraryClass);
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* ufn = cls ? R::FindFunction(cls, P::name::ConvStringToNameFn) : nullptr;
    if (!ufn) {
        UE_LOGE("fname_utils: Conv_StringToName was not found, so the native FName constructor cannot be located");
        return 0;
    }
    std::uintptr_t func = 0;
    if (!SafeReadBytes(static_cast<std::uint8_t*>(ufn) + P::off::UFunction_Func, &func, sizeof(func)) || !func) {
        UE_LOGE("fname_utils: the native Func of Conv_StringToName cannot be read");
        return 0;
    }
    if (!MainTextRange(w.text, w.textSize) || func < w.text || func >= w.text + w.textSize) {
        UE_LOGE("fname_utils: the native Func of Conv_StringToName is not in the game's code");
        return 0;
    }
    thunk = CD::FollowStub(func);
    std::uintptr_t end = 0;
    if (!FunctionEnd(thunk, end) || end <= thunk) {
        UE_LOGE("fname_utils: the thunk of Conv_StringToName has no entry in the exception directory");
        return 0;
    }
    const size_t size = static_cast<size_t>(end - thunk);
    ScanForAddCall(thunk, size, w);
    CD::Site callees[kMaxCallees];
    const size_t n = CD::CallTargets(thunk, size, callees, kMaxCallees);
    for (size_t i = 0; i < n; ++i) ScanForAddCall(CD::FollowStub(callees[i].target), kCalleeBytes, w);
    if (w.targets != 1) {
        UE_LOGE("fname_utils: the walk under Conv_StringToName (thunk +0x%zX bytes, %zu callees) found %d FNAME_Add call(s) to %zu "
                "distinct target(s), where exactly one is required",
                size, n, w.sites, w.targets);
        return 0;
    }
    return w.target[0];
}

}  // namespace

bool ResolveNative(unsigned long long msSinceProcessStart, bool redArm) {
    if (g_ctor.load(std::memory_order_acquire)) return true;
    if (redArm) {
        UE_LOGW("fname_utils: RED ARM -- the native FName constructor is refused, as a build that has none");
        SL::Record(SL::Scan::FNameCtor, false);
        return false;
    }
    std::uintptr_t base = 0;
    size_t imageSize = 0;
    MainModuleRange(base, imageSize);
    Walk w;
    std::uintptr_t thunk = 0;
    const std::uintptr_t ctor = WalkForCtor(w, thunk);
    bool found = false;
    if (ctor) {
        std::uint8_t head[1];
        if (ctor != FunctionStart(ctor) || !SafeReadBytes(reinterpret_cast<const void*>(ctor), head, sizeof(head)) ||
            head[0] == 0xCC || head[0] == 0x00) {
            UE_LOGE("fname_utils: the walk's target rva=0x%llX is not a function entry", static_cast<unsigned long long>(ctor - base));
        } else {
            found = Selftest(ctor);
        }
    }
    if (found) {
        g_ctor.store(ctor, std::memory_order_release);
        UE_LOGI("fname_utils: native FName constructor rva=0x%llX (thunk rva=0x%llX, FNAME_Add call at rva=0x%llX), resolved %llu ms "
                "after the process started",
                static_cast<unsigned long long>(ctor - base), static_cast<unsigned long long>(thunk - base),
                static_cast<unsigned long long>(w.firstSite - base), msSinceProcessStart);
    } else {
        UE_LOGE("fname_utils: the native FName constructor was NOT resolved (%llu ms after the process started) -- no multiplayer "
                "session starts on this build", msSinceProcessStart);
    }
    SL::Record(SL::Scan::FNameCtor, found);
    return found;
}

namespace {

void* g_kslCdo = nullptr;
void* g_convStrToNameFn = nullptr;
// Param-name resolution: stock UE4 uses `InString` but some VOTV cooks emit
// lowercase `inString` (same drift as Conv_StringToText), so probe
// both via FindParamOffset, which does not log on a miss.
const wchar_t* g_convStrToNameInputParam = nullptr;

// The missing-parameter warning is said once (ftext_utils' Resolve).
bool g_warnedParam = false;

bool Resolve() {
    if (g_kslCdo && g_convStrToNameFn && g_convStrToNameInputParam) return true;
    if (!g_kslCdo) g_kslCdo = R::FindClassDefaultObject(P::name::KismetStringLibraryClass);
    if (g_kslCdo && !g_convStrToNameFn) {
        if (void* kc = R::ClassOf(g_kslCdo)) {
            g_convStrToNameFn = R::FindFunction(kc, P::name::ConvStringToNameFn);
        }
    }
    if (g_convStrToNameFn && !g_convStrToNameInputParam) {
        // The lookup compares insensitively, so the cook's own casing does not matter here; what
        // is tested is whether the parameter exists.
        if (R::FindParamOffset(g_convStrToNameFn, L"InString") >= 0) {
            g_convStrToNameInputParam = L"InString";
        } else if (!g_warnedParam) {
            g_warnedParam = true;
            UE_LOGW("fname_utils: Conv_StringToName has no 'InString' parameter -- StringToFName "
                    "will fail every call");
        }
    }
    return g_kslCdo && g_convStrToNameFn && g_convStrToNameInputParam;
}

}  // namespace

R::FName StringToFName(const std::wstring& s) {
    if (s.empty() || !Resolve()) return R::FName{0, 0};
    using ue_wrap::ParamFrame;
    using ue_wrap::Call;
    std::wstring buf(s);
    R::FString fs{};
    fs.Data = buf.data();
    fs.Num  = static_cast<int32_t>(buf.size()) + 1;  // FString::Num counts the null
    fs.Max  = fs.Num;
    ParamFrame f(g_convStrToNameFn);
    if (!f.SetRaw(g_convStrToNameInputParam, &fs, sizeof(fs))) {
        UE_LOGW("fname_utils::StringToFName: SetRaw failed on '%ls'",
                g_convStrToNameInputParam);
        return R::FName{0, 0};
    }
    if (!Call(g_kslCdo, f)) {
        UE_LOGW("fname_utils::StringToFName: ProcessEvent call failed");
        return R::FName{0, 0};
    }
    return f.Get<R::FName>(L"ReturnValue");
}

bool Resolved() { return Resolve(); }

}  // namespace ue_wrap::fname_utils
