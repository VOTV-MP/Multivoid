// ue_wrap/core/trace.cpp -- see ue_wrap/core/trace.h.

#include "ue_wrap/core/trace.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/hit_result.h"

#include <cstdint>

namespace ue_wrap::trace {
namespace {

namespace R = reflection;

// Resolved once; the KismetSystemLibrary CDO + UFunction are process-stable native
// objects -- never GC'd, latch-safe (same latch shape as kerfur.cpp's KSL latch).
void* g_kslCdo  = nullptr;  // Default__KismetSystemLibrary (the static-call dispatch object)
void* g_traceFn = nullptr;  // LineTraceSingleForObjects
void* g_sphereFn = nullptr; // SphereTraceSingleForObjects

// The set {WorldStatic, WorldDynamic} (EObjectTypeQuery1=0, 2=1; TEnumAsByte = 1 byte each).
constexpr uint8_t kStatDyn[2] = {0, 1};

// An in-param TArray the engine only READS (const ref): it never reallocs or frees the buffer, so the
// caller's own array backs it.
#pragma pack(push, 4)
struct TArrayControl { void* data; int32_t num; int32_t max; };
#pragma pack(pop)

// The FHitResult read buffer is on the stack, its size read from the live OutHit parameter (0x88 in 4.27).
constexpr int32_t kHitBytes = 256;

bool Resolved() {
    if (!g_kslCdo) g_kslCdo = R::FindClassDefaultObject(L"KismetSystemLibrary");
    if (!g_traceFn || !g_sphereFn) {
        if (void* kc = R::FindClass(L"KismetSystemLibrary")) {
            if (!g_traceFn) g_traceFn = R::FindFunction(kc, L"LineTraceSingleForObjects");
            if (!g_sphereFn) g_sphereFn = R::FindFunction(kc, L"SphereTraceSingleForObjects");
        }
    }
    return g_traceFn && g_kslCdo;
}

// The trace over `types`, ignoring `ignore`, run into `f`. False when unresolvable.
bool Run(ParamFrame& f, void* worldCtx, const FVector& start, const FVector& end, const uint8_t* types,
         int32_t nTypes, void* const* ignore, int32_t nIgnore) {
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", worldCtx);
    f.Set<ue_wrap::FVector>(L"Start", start);
    f.Set<ue_wrap::FVector>(L"End", end);
    TArrayControl objTypes{const_cast<uint8_t*>(types), nTypes, nTypes};
    f.SetRaw(L"ObjectTypes", &objTypes, sizeof(objTypes));
    f.Set<bool>(L"bTraceComplex", false);
    // ActorsToIgnore stays the zero-initialized empty TArray (frame is zeroed) when nothing is named;
    // DrawDebugType 0 = None; OutHit is an in-frame zeroed FHitResult (POD members
    // only -- FName/floats/weak ptrs -- so no destructor concerns on our frame).
    if (nIgnore > 0) {
        TArrayControl ignored{const_cast<void**>(ignore), nIgnore, nIgnore};
        f.SetRaw(L"ActorsToIgnore", &ignored, sizeof(ignored));
    }
    f.Set<bool>(L"bIgnoreSelf", true);
    return ue_wrap::Call(g_kslCdo, f);
}

// The result of a trace that ran into `f`: 1 blocked, 0 clear, -1 a blocking hit that did not read. A non-null `out` is filled
// with the first blocking hit (`size` is the OutHit parameter's size).
int Read(ParamFrame& f, void* worldCtx, void* const* ignore, int32_t nIgnore, Hit* out, int32_t size) {
    const bool blocked = f.Get<bool>(L"ReturnValue");
    if (!out) return blocked ? 1 : 0;
    *out = Hit{};
    out->blocked = blocked;
    if (!blocked) return 0;
    unsigned char raw[kHitBytes];
    hit_result::Hit hit;
    if (!f.GetRaw(L"OutHit", raw, size) || !hit_result::Parse(raw, size, &hit)) return -1;
    out->point = hit.location;
    out->normal = hit.normal;
    out->distance = hit.distance;
    out->startInside = hit.startInside;
    out->actor = hit.actor;
    out->component = hit.component;
    out->physMaterial = hit.physMaterial;
    // The engine must not report an actor it was told to ignore (or the context actor, which bIgnoreSelf ignores). One
    // reported means ActorsToIgnore did not take effect and every verdict drawn from this trace is wrong: said once.
    static bool sSaid = false;
    bool ignored = out->actor && out->actor == worldCtx;
    for (int32_t i = 0; i < nIgnore && !ignored; ++i) ignored = out->actor && out->actor == ignore[i];
    if (ignored && !sSaid) {
        sSaid = true;
        UE_LOGE("trace: the engine reported an actor on the ignore list (%p) as the first blocking hit -- "
                "ActorsToIgnore did not take effect for this trace", out->actor);
    }
    return 1;
}

// A KismetSystemLibrary trace asked by one parameter of its own (a channel, a profile): the function and its OutHit
// parameter's size, each read once.
struct KeyedLine {
    const wchar_t* function;
    const wchar_t* keyParam;
    void*          fn = nullptr;
    int32_t        outHit = 0;
};

// That trace from `start` to `end`, asked by `key`; `radius` is a sphere's or a capsule's and `halfCm` a capsule's, 0 for
// a shape without it. False as LineHitForObjects.
template <class Key>
bool Keyed(KeyedLine& line, const Key& key, void* worldCtx, const FVector& start, const FVector& end,
           void* const* ignore, int32_t nIgnore, Hit* out, float radius = 0.f, float halfCm = 0.f) {
    if (!worldCtx || !out || nIgnore < 0 || (nIgnore > 0 && !ignore)) return false;
    if (!g_kslCdo) g_kslCdo = R::FindClassDefaultObject(L"KismetSystemLibrary");
    if (!line.fn)
        if (void* kc = R::FindClass(L"KismetSystemLibrary")) line.fn = R::FindFunction(kc, line.function);
    if (!line.fn || !g_kslCdo) return false;
    if (line.outHit <= 0) line.outHit = R::FindParamSize(line.fn, L"OutHit");
    if (line.outHit <= 0 || line.outHit > kHitBytes || !hit_result::Readable()) return false;
    ParamFrame f(line.fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", worldCtx);
    f.Set<ue_wrap::FVector>(L"Start", start);
    f.Set<ue_wrap::FVector>(L"End", end);
    if (!f.Set<Key>(line.keyParam, key)) return false;  // unasked, the trace would answer for another key
    if (radius > 0.f && !f.Set<float>(L"Radius", radius)) return false;
    if (halfCm > 0.f && !f.Set<float>(L"HalfHeight", halfCm)) return false;
    f.Set<bool>(L"bTraceComplex", false);
    if (nIgnore > 0) {
        TArrayControl ignored{const_cast<void**>(ignore), nIgnore, nIgnore};
        f.SetRaw(L"ActorsToIgnore", &ignored, sizeof(ignored));
    }
    f.Set<bool>(L"bIgnoreSelf", true);
    if (!ue_wrap::Call(g_kslCdo, f)) return false;
    return Read(f, worldCtx, ignore, nIgnore, out, line.outHit) >= 0;
}

// The trace: 1 blocked, 0 clear, -1 unresolvable (also a bad argument, or a blocking hit whose FHitResult did
// not read). A non-null `out` is filled with the first blocking hit, and needs FHitResult's layout resolved
// before the trace runs: a hit that cannot be read answers -1, never a clear line.
int Cast(void* worldCtx, const FVector& start, const FVector& end, const uint8_t* types, int32_t nTypes,
         void* const* ignore, int32_t nIgnore, Hit* out, float radius = 0.f) {
    if (!worldCtx || !types || nTypes <= 0 || nIgnore < 0 || (nIgnore > 0 && !ignore) || !Resolved()) return -1;
    // A sphere trace of `radius` over the same set (SphereTraceSingleForObjects); a radius of 0 is the line's.
    void* const traceFn = radius > 0.f ? g_sphereFn : g_traceFn;
    if (!traceFn) return -1;
    static int32_t s_outHit = 0;  // the OutHit parameter's size, read once
    if (out && s_outHit <= 0) s_outHit = R::FindParamSize(g_traceFn, L"OutHit");
    const int32_t size = s_outHit;
    if (out && (size <= 0 || size > kHitBytes || !hit_result::Readable())) return -1;
    ParamFrame f(traceFn);
    if (radius > 0.f) f.Set<float>(L"Radius", radius);
    if (!Run(f, worldCtx, start, end, types, nTypes, ignore, nIgnore)) return -1;
    return Read(f, worldCtx, ignore, nIgnore, out, size);
}

// One KismetSystemLibrary overlap call, whose shape parameters `shape` writes; `fn` keeps the function of `name`.
template <class Shape>
bool Overlap(void*& fn, const wchar_t* name, const Shape& shape, void* worldCtx, const uint8_t* types, int32_t nTypes,
             void* const* ignore, int32_t nIgnore, void** out, int32_t maxOut, int32_t* count) {
    if (count) *count = 0;
    if (!worldCtx || !types || nTypes <= 0 || !out || maxOut <= 0 || !count || nIgnore < 0 || (nIgnore > 0 && !ignore))
        return false;
    if (!g_kslCdo) g_kslCdo = R::FindClassDefaultObject(L"KismetSystemLibrary");
    if (!fn)
        if (void* kc = R::FindClass(L"KismetSystemLibrary")) fn = R::FindFunction(kc, name);
    if (!fn || !g_kslCdo) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", worldCtx);
    shape(f);
    TArrayControl objTypes{const_cast<uint8_t*>(types), nTypes, nTypes};
    f.SetRaw(L"ObjectTypes", &objTypes, sizeof(objTypes));
    if (nIgnore > 0) {
        TArrayControl ignored{const_cast<void**>(ignore), nIgnore, nIgnore};
        f.SetRaw(L"ActorsToIgnore", &ignored, sizeof(ignored));
    }
    if (!ue_wrap::Call(g_kslCdo, f)) return false;
    // OutActors is the engine's own array, filled on the engine heap: read it and release it there.
    TArrayControl got{};
    if (!f.GetRaw(L"OutActors", &got, sizeof(got))) return false;
    if (got.data && got.num > 0) {
        void* const* actors = static_cast<void* const*>(got.data);
        const int32_t n = got.num < maxOut ? got.num : maxOut;
        for (int32_t i = 0; i < n; ++i) out[i] = actors[i];
        *count = n;
    }
    if (got.data) R::EngineFree(got.data);
    return true;
}

}  // namespace

bool LineHitForObjects(void* worldCtx, const FVector& start, const FVector& end, const uint8_t* objectTypes,
                       int32_t nTypes, void* const* ignore, int32_t nIgnore, Hit* out) {
    return out && Cast(worldCtx, start, end, objectTypes, nTypes, ignore, nIgnore, out) >= 0;
}

bool CapsuleDrop(void* worldCtx, const FVector& centre, float radius, float halfCm, float downCm, void* const* ignore,
                 int32_t nIgnore, Hit* out) {
    static const R::FName s_pawn = fname_utils::StringToFName(L"Pawn");
    // NAME_None is no profile to ask by.
    if (s_pawn.ComparisonIndex == 0 || !(radius > 0.f) || halfCm < radius || !(downCm > 0.f) || !hit_result::SweepReadable())
        return false;
    static KeyedLine s_line{L"CapsuleTraceSingleByProfile", L"ProfileName"};
    return Keyed(s_line, s_pawn, worldCtx, centre, {centre.X, centre.Y, centre.Z - downCm}, ignore, nIgnore, out, radius,
                 halfCm);
}

bool LineHitChannel(void* worldCtx, const FVector& start, const FVector& end, uint8_t channel, void* const* ignore,
                    int32_t nIgnore, Hit* out) {
    static KeyedLine s_line{L"LineTraceSingle", L"TraceChannel"};
    return Keyed(s_line, channel, worldCtx, start, end, ignore, nIgnore, out);
}

bool SphereHitChannel(void* worldCtx, const FVector& start, const FVector& end, float radius, uint8_t channel,
                      void* const* ignore, int32_t nIgnore, Hit* out) {
    static KeyedLine s_line{L"SphereTraceSingle", L"TraceChannel"};
    return radius > 0.f && Keyed(s_line, channel, worldCtx, start, end, ignore, nIgnore, out, radius);
}

bool SphereHitForObjects(void* worldCtx, const FVector& start, const FVector& end, float radius, const uint8_t* objectTypes,
                         int32_t nTypes, void* const* ignore, int32_t nIgnore, Hit* out) {
    return out && radius > 0.f && Cast(worldCtx, start, end, objectTypes, nTypes, ignore, nIgnore, out, radius) >= 0;
}

int LineBlockedStatDyn(void* worldCtx, const FVector& start, const FVector& end) {
    return Cast(worldCtx, start, end, kStatDyn, 2, nullptr, 0, nullptr);
}

bool LineHitStatDyn(void* worldCtx, const FVector& start, const FVector& end, Hit* out) {
    return LineHitForObjects(worldCtx, start, end, kStatDyn, 2, nullptr, 0, out);
}

bool SphereOverlapActors(void* worldCtx, const FVector& center, float radius, const uint8_t* objectTypes, int32_t nTypes,
                         void* const* ignore, int32_t nIgnore, void** out, int32_t maxOut, int32_t* count) {
    if (count) *count = 0;
    static void* s_fn = nullptr;
    return Overlap(s_fn, L"SphereOverlapActors", [&](ParamFrame& f) {
        f.Set<ue_wrap::FVector>(L"SpherePos", center);
        f.Set<float>(L"SphereRadius", radius);
    }, worldCtx, objectTypes, nTypes, ignore, nIgnore, out, maxOut, count);
}

bool BoxOverlapActors(void* worldCtx, const FVector& center, const FVector& halfExtent, const uint8_t* objectTypes,
                      int32_t nTypes, void* const* ignore, int32_t nIgnore, void** out, int32_t maxOut, int32_t* count) {
    static void* s_fn = nullptr;
    return Overlap(s_fn, L"BoxOverlapActors", [&](ParamFrame& f) {
        f.Set<ue_wrap::FVector>(L"BoxPos", center);
        f.Set<ue_wrap::FVector>(L"BoxExtent", halfExtent);
    }, worldCtx, objectTypes, nTypes, ignore, nIgnore, out, maxOut, count);
}

}  // namespace ue_wrap::trace
