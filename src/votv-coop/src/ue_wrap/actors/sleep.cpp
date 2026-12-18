// ue_wrap/actors/sleep.cpp -- see ue_wrap/actors/sleep.h.

#include "ue_wrap/actors/sleep.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/engine/engine.h"  // GetWorldContext, TryGetActorLocation
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"

#include <vector>

namespace ue_wrap::sleep {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

int32_t g_offIsSleep = -1;     // mainGamemode.isSleep
int32_t g_offDreamProb = -1;   // mainGamemode.dreamProbability (-1 = the SP sentinel)
int32_t g_offBed = -1;         // mainGamemode.bed (Abed_C*)
int32_t g_offOrigPawn = -1;    // mainGamemode.origPawn (APawn*)
int32_t g_offDreaming = -1;    // mainGamemode.dreaming
int32_t g_offNightmaresOn = -1;  // mainGamemode.nightmaresEnabled (the player's setting)
void* g_wakeupFn = nullptr;    // gamemode.wakeup()
void* g_createDreamFn = nullptr;  // gamemode.createDream(customDream)
void* g_sleepFn = nullptr;     // gamemode.sleep(bed, dropItem, ignoreRagdoll)

void* g_gsCdo = nullptr;            // GameplayStatics CDO
void* g_setDilationFn = nullptr;    // SetGlobalTimeDilation(WorldContextObject, TimeDilation)
void* g_getDilationFn = nullptr;    // GetGlobalTimeDilation(WorldContextObject) -> float

bool g_coreResolved = false;  // isSleep, dreamProbability, bed and the dilation setter

bool IsCdo(void* obj) { return R::NameStartsWith(R::NameOf(obj), L"Default__"); }

void OnStaticsInstance(void* ctx, void* obj, int32_t) {
    void*& found = *static_cast<void**>(ctx);
    if (!found && IsCdo(obj)) found = obj;
}

// The GameplayStatics default object: the one listed instance of `cls` that is named Default__*, through the index and
// never the object array. A class is loaded when its default object is made, so the callback below finds it here.
void* FindStaticsCdo(void* cls) {
    void* found = nullptr;
    object_index::ForEachInstance(cls, &OnStaticsInstance, &found);
    return found;
}

// Says the lane resolved, once for each listing that completes it.
void Conclude() {
    const bool core = g_offIsSleep >= 0 && g_offDreamProb >= 0 && g_offBed >= 0 && g_setDilationFn;
    if (!core || g_coreResolved) return;
    g_coreResolved = true;
    UE_LOGI("sleep: resolved (isSleep=0x%X dreamProb=0x%X bed=0x%X origPawn=0x%X sleep=%s "
            "dilation set/get=%s/%s)",
            g_offIsSleep, g_offDreamProb, g_offBed, g_offOrigPawn,
            g_sleepFn ? "yes" : "NO", g_setDilationFn ? "yes" : "NO",
            g_getDilationFn ? "yes" : "NO");
}

// Runs when mainGamemode_C is loaded, and again each time it loads again (class_ready). A member a loaded class lacks does
// not appear later, so an optional one that is missing stays missing for this listing.
void OnGamemodeLoaded(void*, void* gmCls) {
    g_coreResolved = false;
    g_offIsSleep = R::FindPropertyOffset(gmCls, L"isSleep");
    g_offDreamProb = R::FindPropertyOffset(gmCls, L"dreamProbability");
    g_offBed = R::FindPropertyOffset(gmCls, L"bed");
    g_offOrigPawn = R::FindPropertyOffset(gmCls, L"origPawn");
    g_sleepFn = R::FindFunction(gmCls, L"sleep");
    g_offDreaming = R::FindPropertyOffset(gmCls, L"dreaming");
    g_offNightmaresOn = R::FindPropertyOffset(gmCls, L"nightmaresEnabled");
    g_wakeupFn = R::FindFunction(gmCls, L"wakeup");
    g_createDreamFn = R::FindFunction(gmCls, L"createDream");
    Conclude();
}

// Runs when GameplayStatics is loaded (class_ready): its default object, and the two verbs read off its class.
void OnStaticsLoaded(void*, void* gsCls) {
    g_coreResolved = false;
    g_gsCdo = FindStaticsCdo(gsCls);
    g_setDilationFn = R::FindFunction(gsCls, L"SetGlobalTimeDilation");
    g_getDilationFn = R::FindFunction(gsCls, L"GetGlobalTimeDilation");
    if (!g_gsCdo) UE_LOGW("sleep: the GameplayStatics default object is not listed -- time dilation stays off");
    Conclude();
}

}  // namespace

bool EnsureResolved() {
    if (g_coreResolved) return true;
    static bool s_asked = false;
    if (!s_asked)
        s_asked = class_ready::WhenLoaded(L"mainGamemode_C", &OnGamemodeLoaded, nullptr) &&
                  class_ready::WhenLoaded(P::name::GameplayStaticsClass, &OnStaticsLoaded, nullptr);
    return g_coreResolved;
}

bool IsSleeping() {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offIsSleep < 0) return false;
    return *(reinterpret_cast<uint8_t*>(gm) + g_offIsSleep) != 0;
}

std::wstring BedClassName() {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offBed < 0) return std::wstring();
    void* bed = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + g_offBed);
    if (!bed || !R::IsLive(bed)) return std::wstring();
    return R::ClassNameOf(bed);
}

void* OrigPawn() {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offOrigPawn < 0) return nullptr;
    void* pawn = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + g_offOrigPawn);
    return (pawn && R::IsLive(pawn)) ? pawn : nullptr;
}

bool ReadNightmareChance(float& out) {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offNightmaresOn < 0 || g_offBed < 0) return false;
    if (*(reinterpret_cast<uint8_t*>(gm) + g_offNightmaresOn) == 0) { out = 0.f; return true; }
    // What the game's bedSleepProb() answers with no dreamProbability override: the bed's own dreamProb, and 0.15 with
    // no bed (the literal at mainGamemode.cpp:15277). The function is not called: it prints its figure on screen.
    out = 0.15f;
    void* bed = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(gm) + g_offBed);
    if (!bed || !R::IsLive(bed)) return true;
    // The bed's own field: a bed subclass is a new class, so the offset is asked of each one met, and a class reborn at
    // the same address in another world is asked again.
    static void* s_bedCls = nullptr;
    static uint32_t s_bedWorld = 0;
    static int32_t s_offBedProb = -1;
    void* cls = R::ClassOf(bed);
    const uint32_t world = world_identity::Generation();
    if (cls != s_bedCls || world != s_bedWorld) {
        s_bedCls = cls;
        s_bedWorld = world;
        s_offBedProb = R::FindPropertyOffset(cls, L"dreamProb");
    }
    if (s_offBedProb >= 0) out = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(bed) + s_offBedProb);
    return true;
}

bool IsDreaming() {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offDreaming < 0) return false;
    return *(reinterpret_cast<uint8_t*>(gm) + g_offDreaming) != 0;
}

bool BeginNightmare(void* customDream) {
    void* gm = world_singleton::Gamemode();
    if (!gm || !g_wakeupFn || !g_createDreamFn) return false;
    ue_wrap::ParamFrame wake(g_wakeupFn);
    if (!wake.valid() || !ue_wrap::Call(gm, wake)) return false;
    ue_wrap::ParamFrame dream(g_createDreamFn);
    if (!dream.valid() || (customDream && !dream.Set<void*>(L"customDream", customDream))) return false;
    return ue_wrap::Call(gm, dream);
}

bool SetDreamProbability(float v) {
    void* gm = world_singleton::Gamemode();
    if (!gm || g_offDreamProb < 0) return false;
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(gm) + g_offDreamProb) = v;
    return true;
}

bool SetGlobalTimeDilation(float v) {
    if (!g_gsCdo || !g_setDilationFn) return false;
    void* ctx = ue_wrap::engine::GetWorldContext();
    if (!ctx) return false;
    ue_wrap::ParamFrame f(g_setDilationFn);
    if (!f.valid()) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    f.Set<float>(L"TimeDilation", v);
    return ue_wrap::Call(g_gsCdo, f);
}

float GetGlobalTimeDilation() {
    if (!g_gsCdo || !g_getDilationFn) return -1.f;
    void* ctx = ue_wrap::engine::GetWorldContext();
    if (!ctx) return -1.f;
    ue_wrap::ParamFrame f(g_getDilationFn);
    if (!f.valid()) return -1.f;
    f.Set<void*>(L"WorldContextObject", ctx);
    if (!ue_wrap::Call(g_gsCdo, f)) return -1.f;
    return f.Get<float>(L"ReturnValue");
}

namespace {

// The PLACED base bed is a cooked SUBCLASS (bed_b_C / bed_m_C / ... -- the 00:17 smoke proved zero exact bed_C
// instances), so a bed is matched by descent from bed_C and never by class name. The one test both finders use.
void* BedBase() { return object_index::ClassByName(L"bed_C"); }
bool IsBedClass(void* cls, void* base) { return cls && base && R::IsDescendantOfAny(cls, &base, 1); }

struct BedPick {
    void* base = nullptr;
    std::vector<void*> classes;
    FVector from;
    void* best = nullptr;
    float bestD2 = 0.f;
};

void OnBedClass(void* ctx, void* cls, void*) {
    auto* p = static_cast<BedPick*>(ctx);
    if (IsBedClass(cls, p->base)) p->classes.push_back(cls);
}

void OnBedInstance(void* ctx, void* obj, int32_t) {
    auto* p = static_cast<BedPick*>(ctx);
    if (IsCdo(obj)) return;
    FVector at;
    if (!engine::TryGetActorLocation(obj, at)) return;
    const float dx = at.X - p->from.X, dy = at.Y - p->from.Y, dz = at.Z - p->from.Z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (!p->best || d2 < p->bestD2) {
        p->best = obj;
        p->bestD2 = d2;
    }
}

}  // namespace

void* FindBed() {
    // One-shot walk over the object array; never on a hot path.
    void* const base = BedBase();
    if (!base) return nullptr;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = R::ObjectAt(i);
        if (!obj || !R::IsLive(obj)) continue;
        if (!IsBedClass(R::ClassOf(obj), base)) continue;
        if (IsCdo(obj)) continue;
        return obj;
    }
    return nullptr;
}

void* NearestBed(const FVector& from) {
    BedPick pick;
    pick.base = BedBase();
    pick.from = from;
    if (!pick.base) return nullptr;
    object_index::ForEachClass(&OnBedClass, &pick);
    for (void* cls : pick.classes) object_index::ForEachInstance(cls, &OnBedInstance, &pick);
    return pick.best;
}

bool CallSleep(void* bed) {
    void* gm = world_singleton::Gamemode();
    if (!gm || !g_sleepFn || !bed) return false;
    ue_wrap::ParamFrame f(g_sleepFn);
    if (!f.valid()) return false;
    if (!f.Set<void*>(L"bed", bed)) return false;
    f.Set<bool>(L"dropItem", false);
    f.Set<bool>(L"ignoreRagdoll", true);
    return ue_wrap::Call(gm, f);
}

}  // namespace ue_wrap::sleep
