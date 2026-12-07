// coop/dev/build_state_probe_take.cpp -- the building-state probe's watches over one poster take: every actor a
// FinishSpawningActor returns while the take's call runs, every K2_DestroyActor in it (and any later destroy of an actor
// born in it), and mainPlayer_C::pickupObjectDirect before and after its body. They say, cancel nothing, and are armed
// only from TakeBegin to TakeEnd. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/net/net_clock.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowFinish, "build_state_probe", L"GameplayStatics", L"FinishSpawningActor", Declared);
UE_FACT_FN(kRowDestroy, "build_state_probe", L"Actor", L"K2_DestroyActor", Declared);
UE_FACT_FN(kRowPickup, "build_state_probe", L"mainPlayer_C", L"pickupObjectDirect", Declared);

constexpr int      kPickupTag = 0x42535054;   // 'BSPT'
constexpr uint64_t kRetryMs = 1000;
constexpr int      kHookTries = 10;
constexpr size_t   kMaxBirths = 32;

// An actor a finish returned inside the take's call, held by slot and serial.
struct Birth {
    ue_wrap::CachedObjRef ref;
    void*                 raw;
    std::string           cls;
};

std::vector<Birth> g_births;
bool  g_open = false;   // the take's call is running: every finish, destroy and pickup is said
void* g_finishFn = nullptr;
void* g_destroyFn = nullptr;
bool  g_pickReg = false, g_pickSettled = false, g_pickLive = false;
bool  g_finishHooked = false, g_destroyHooked = false, g_hooksSettled = false, g_said = false;
int   g_tries = 0;
uint64_t g_nextTryMs = 0;

std::string CallerName() {
    const UH::CallerFrame f = UH::CurrentCallerFrame();
    return f.function ? Narrow(R::ToString(R::NameOf(f.function))) : std::string("native");
}

bool Tracked(void* actor) {
    for (const Birth& b : g_births)
        if (b.raw == actor) return true;
    return false;
}

// The finish's own return, after the actor's construction and begin-play: a null is a spawn that did not stand.
void OnFinish(void* /*context*/, void* source, void* result) {
    if (!g_open) return;
    if (!result || !R::IsLive(result)) {
        Event("take POST FinishSpawningActor returned %s: source=%s caller=%s", result ? "a dead object" : "null",
              ClassOrNull(source).c_str(), CallerName().c_str());
        return;
    }
    const std::string cls = ClassOrNull(result);
    if (g_births.size() < kMaxBirths) {
        g_births.emplace_back();
        g_births.back().raw = result;
        g_births.back().cls = cls;
        g_births.back().ref.Set(result);
    }
    Event("take POST FinishSpawningActor returned %p class=%s %s source=%s caller=%s", result, cls.c_str(),
          TransformOf(result).c_str(), ClassOrNull(source).c_str(), CallerName().c_str());
}

void OnDestroy(void* actor, void* source, void* /*result*/) {
    const bool tracked = Tracked(actor);
    if (!g_open && !tracked) return;
    Event("take POST K2_DestroyActor on %p class=%s born_in_the_call=%d source=%s caller=%s", actor,
          actor ? Narrow(R::ClassNameOf(actor)).c_str() : "null", tracked ? 1 : 0, ClassOrNull(source).c_str(),
          CallerName().c_str());
}

// The argument is read at the PRE, where it is surely live; the POST says whether a birth of the call still stands.
void SayPick(bool pre, const SG::Call& c) {
    void* arg = nullptr;
    const int32_t off = R::FindParamOffset(c.function, L"actor");
    if (off >= 0 && c.locals) std::memcpy(&arg, c.locals + off, sizeof(arg));
    std::string what;
    if (pre) {
        what = " class=" + ClassOrNull(arg) + (arg ? " " + TransformOf(arg) : std::string());
    } else {
        for (const Birth& b : g_births)
            if (b.raw == arg) what = b.ref.Alive() ? " (a birth of the call: LIVE)" : " (a birth of the call: gone)";
    }
    void* held = ReadObjectField(c.object, L"holding_actor");
    Event("take %s pickupObjectDirect on %p actor=%p%s | holding_actor=%s caller=%s ours=%d", pre ? "PRE" : "POST", c.object, arg,
          what.c_str(), held ? ClassOrNull(held).c_str() : "none",
          c.callerFunction ? Narrow(R::ToString(R::NameOf(c.callerFunction))).c_str() : "native", c.fromOurCode ? 1 : 0);
}

SG::Verdict OnPickPre(const SG::Call& c) {
    if (g_open) SayPick(true, c);
    return SG::Verdict::Run;
}

void OnPickPost(const SG::Call& c) {
    if (g_open) SayPick(false, c);
}

// One post hook: installed disarmed, so a native every Blueprint calls pays a load and a branch outside the take.
bool Hook(const ue_wrap::facts::Function& row, UH::PostNativeCallback cb, void*& fn) {
    const ue_wrap::facts::Resolved r = ue_wrap::facts::Resolve(row);
    if (!r || !UH::InstallPostHook(r, cb, false)) return false;
    fn = r.Fn();
    return true;
}

}  // namespace

bool TakeWatchSettled() {
    if (g_said) return true;
    if (!g_pickSettled) {
        if (!g_pickReg) g_pickReg = SG::WatchName(kRowPickup, kPickupTag, &OnPickPre, &OnPickPost);
        if (!g_pickReg) {
            g_pickSettled = SG::IsInstalled();   // refused for good: said by the gate
        } else {
            SG::ResolvePendingNames();
            g_pickLive = SG::NameWatchLive(kRowPickup, kPickupTag);
            g_pickSettled = g_pickLive || SG::NameWatchSettled(kRowPickup, kPickupTag);
        }
    }
    const uint64_t now = coop::net::NowMs();
    if (!g_hooksSettled && now >= g_nextTryMs) {
        g_nextTryMs = now + kRetryMs;
        g_finishHooked = g_finishHooked || Hook(kRowFinish, &OnFinish, g_finishFn);
        g_destroyHooked = g_destroyHooked || Hook(kRowDestroy, &OnDestroy, g_destroyFn);
        g_hooksSettled = (g_finishHooked && g_destroyHooked) || ++g_tries >= kHookTries;
    }
    if (g_pickSettled && g_hooksSettled) {
        g_said = true;
        Info("p3 take watches: pickupObjectDirect %s, FinishSpawningActor %s, K2_DestroyActor %s", g_pickLive ? "live" : "dead",
             g_finishHooked ? "live" : "dead", g_destroyHooked ? "live" : "dead");
    }
    return g_said;
}

void TakeBegin() {
    g_births.clear();
    g_open = true;
    if (g_finishFn) UH::SetArmed(g_finishFn, &OnFinish, true);
    if (g_destroyFn) UH::SetArmed(g_destroyFn, &OnDestroy, true);
}

void TakeCallEnd() {
    g_open = false;
    Event("take call ended: %zu actor(s) finished in it", g_births.size());
}

void TakeSay(const char* when) {
    for (const Birth& b : g_births) {
        if (b.ref.Alive()) Event("take %s: born %p class=%s LIVE %s", when, b.raw, b.cls.c_str(), TransformOf(b.raw).c_str());
        else Event("take %s: born %p class=%s gone", when, b.raw, b.cls.c_str());
    }
}

void* TakeBirthOfClass(const std::wstring& cls) {
    const std::string want = Narrow(cls);
    for (const Birth& b : g_births)
        if (b.cls == want && b.ref.Alive()) return b.raw;
    return nullptr;
}

void TakeEnd() {
    g_open = false;
    if (g_finishFn) UH::SetArmed(g_finishFn, &OnFinish, false);
    if (g_destroyFn) UH::SetArmed(g_destroyFn, &OnDestroy, false);
    g_births.clear();
}

void ResetTake() { TakeEnd(); }

}  // namespace coop::dev::build_state_probe::detail
