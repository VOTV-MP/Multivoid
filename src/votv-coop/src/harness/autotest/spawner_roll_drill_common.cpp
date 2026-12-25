// harness/autotest/spawner_roll_drill_common.cpp -- see harness/autotest/spawner_roll_drill.h.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "spawner_roll_drill.h"  // co-located private header

#include "coop/player/players_registry.h"
#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace harness::autotest::spawner_roll {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowBegin, "dev.spawner_roll_drill", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
UE_FACT_FN(kRowFinish, "dev.spawner_roll_drill", L"GameplayStatics", L"FinishSpawningActor", Declared);

// A wait's end is an event; these two say which peer has stopped.
constexpr const char* kHostHalt = "roll-host-halt";
constexpr const char* kClientHalt = "roll-client-halt";

int g_fails = 0;
bool g_invalid = false;
bool g_haltSaid = false;

// Tells the other peer to stop, once.
void Halt() {
    if (g_haltSaid) return;
    g_haltSaid = true;
    PS::Mark(IsClientRole() ? kClientHalt : kHostHalt, Tally());
}

// The spawner's class, and the ticks after which it is taken to bear nothing (the eyes roll one in twenty).
struct SpawnerRow {
    const wchar_t* cls;
    int maxTicks;
};
constexpr SpawnerRow kSpawners[] = {
    {L"", 0},
    {L"pineconeSpawner_C", 6000},
    {L"ticker_susHoleSpawner_C", 6000},
    {L"ticker_eyers_C", 2000},
};
constexpr int kTicksPerTask = 20;

// The instrument, game thread: `g_want` is set only while this drill's own tick runs.
Spawner g_want = Spawner::None;
bool g_seen = false;
Roll g_roll;
void* g_beginFn = nullptr;
void* g_finishFn = nullptr;
int32_t g_classOff = -1;  // ActorClass in the begin call's parameters
int32_t g_xformOff = -1;  // SpawnTransform

bool IsSpawner(void* source) {
    return g_want != Spawner::None && source &&
           R::NameEquals(R::NameOf(R::ClassOf(source)), kSpawners[static_cast<int>(g_want)].cls);
}

SG::Verdict OnBegin(void* /*context*/, void* source, const uint8_t* parms) {
    if (g_seen || !IsSpawner(source)) return SG::Verdict::Run;
    void* const cls = UH::ReadParam<void*>(parms, g_classOff, nullptr);
    if (!cls) return SG::Verdict::Run;
    const ue_wrap::FTransform at = UH::ReadParam<ue_wrap::FTransform>(parms, g_xformOff, {});
    g_seen = true;
    g_roll.cls = R::ToString(R::NameOf(cls));
    g_roll.at = {at.TX, at.TY, at.TZ};
    g_roll.actor.Reset();
    return SG::Verdict::Run;
}

void OnFinish(void* /*context*/, void* source, void* spawned) {
    if (!g_seen || !spawned || g_roll.actor.Raw() || !IsSpawner(source)) return;
    if (R::ToString(R::NameOf(R::ClassOf(spawned))) == g_roll.cls) g_roll.actor.Set(spawned);
}

void* FindSpawner(const wchar_t* cls) {
    void* found = nullptr;
    if (void* const c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) *static_cast<void**>(ctx) = obj;
        }, &found);
    return found;
}

void TickOnce(void* spawner) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(spawner), L"ReceiveTick");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return;
    f.Set<float>(L"DeltaSeconds", 0.016f);
    ue_wrap::Call(spawner, f);
}

}  // namespace

bool Check(bool ok, const char* what) {
    if (ok) {
        UE_LOGI("spawner-roll: PASS %hs", what);
        return true;
    }
    UE_LOGW("spawner-roll: FAIL %hs", what);
    ++g_fails;
    Halt();
    return false;
}

void Invalid(const char* fmt, ...) {
    char why[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    UE_LOGW("spawner-roll: INVALID %hs", why);
    g_invalid = true;
    Halt();
}

bool Stopped() {
    if (g_fails || g_invalid) return true;
    std::string unused;
    return PS::Peek(IsClientRole() ? kHostHalt : kClientHalt, unused);
}

std::string Tally() { return std::to_string(g_fails) + (g_invalid ? " 1" : " 0"); }
int Fails() { return g_fails; }
bool WasInvalid() { return g_invalid; }

bool AwaitPeer(const char* name, std::string& out, int seconds) {
    const std::string what = std::string("the other peer's signal '") + name + "'";
    return WaitUntil(what.c_str(), seconds, [&] { return PS::Peek(name, out); });
}

bool AwaitPeer(const char* name, int seconds) {
    std::string unused;
    return AwaitPeer(name, unused, seconds);
}

bool InstallInstrument() {
    bool ok = false;
    OnGameThread([&] {
        const ue_wrap::facts::Resolved begin = ue_wrap::facts::Resolve(kRowBegin);
        const ue_wrap::facts::Resolved finish = ue_wrap::facts::Resolve(kRowFinish);
        g_classOff = begin ? R::FindParamOffset(begin.Fn(), L"ActorClass") : -1;
        g_xformOff = begin ? R::FindParamOffset(begin.Fn(), L"SpawnTransform") : -1;
        ok = g_classOff >= 0 && g_xformOff >= 0 && finish && UH::InstallPreHook(begin, &OnBegin, /*armed=*/false) &&
             UH::InstallPostHook(finish, &OnFinish, /*armed=*/false);
        if (ok) {
            g_beginFn = begin.Fn();
            g_finishFn = finish.Fn();
        }
    });
    if (!ok) Invalid("the instrument could not hook the spawn's begin and finish");
    return ok;
}

bool TickForRoll(Spawner which, Roll& out, bool& present) {
    void* const spawner = FindSpawner(kSpawners[static_cast<int>(which)].cls);
    present = spawner != nullptr;
    if (!spawner) return false;
    g_want = which;
    g_seen = false;
    UH::SetArmed(g_beginFn, &OnBegin, true);
    UH::SetArmed(g_finishFn, &OnFinish, true);
    for (int i = 0; i < kTicksPerTask && !g_seen; ++i) TickOnce(spawner);
    UH::SetArmed(g_beginFn, &OnBegin, false);
    UH::SetArmed(g_finishFn, &OnFinish, false);
    g_want = Spawner::None;
    if (g_seen) out = g_roll;
    return g_seen;
}

bool TakeRoll(Spawner which, Roll& out) {
    const SpawnerRow& row = kSpawners[static_cast<int>(which)];
    for (int done = 0; done < row.maxTicks; done += kTicksPerTask) {
        if (Stopped()) return false;
        bool present = true, got = false;
        OnGameThread([&] { got = TickForRoll(which, out, present); });
        if (!present) {
            Invalid("this world holds no %ls", row.cls);
            return false;
        }
        if (got) {
            UE_LOGI("spawner-roll: %ls began a %ls at (%.0f,%.0f,%.0f)", row.cls, out.cls.c_str(), out.at.X, out.at.Y,
                    out.at.Z);
            return true;
        }
    }
    Invalid("%ls bore nothing in %d ticks", row.cls, row.maxTicks);
    return false;
}

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

float LifeSpanLeft(void* actor) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetLifeSpan");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(actor, f)) return -1.f;
    return f.Get<float>(L"ReturnValue");
}

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y;
    return std::sqrt(dx * dx + dy * dy);
}

std::string Text(const ue_wrap::FVector& v) {
    char b[96];
    std::snprintf(b, sizeof(b), "%.1f %.1f %.1f", v.X, v.Y, v.Z);
    return b;
}

void* LocalPawn() { return coop::players::Registry::Get().Local(); }

size_t HolesNear(const ue_wrap::FVector& at) {
    std::vector<void*> holes;
    AC::ListHoles(holes);
    size_t n = 0;
    for (void* h : holes) {
        ue_wrap::FVector p{};
        if (E::TryGetActorLocation(h, p) && Flat(p, at) < 150.f && std::fabs(p.Z - at.Z) < 200.f) ++n;
    }
    return n;
}

void DropsNear(const std::wstring& cls, const ue_wrap::FVector& at, std::vector<void*>& out) {
    struct Ctx {
        const std::wstring& cls;
        const ue_wrap::FVector& at;
        std::vector<void*>& out;
    } ctx{cls, at, out};
    out.clear();
    void* const c = OI::ClassByName(cls.c_str());
    if (!c) return;
    OI::ForEachInstance(c, [](void* raw, void* obj, int32_t) {
        Ctx& x = *static_cast<Ctx*>(raw);
        ue_wrap::FVector p{};
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        if (!E::TryGetActorLocation(obj, p) || Flat(p, x.at) >= 150.f) return;
        if (x.cls == L"prop_C" && ue_wrap::prop::GetPropNameString(obj) != L"pinec_1") return;
        x.out.push_back(obj);
    }, &ctx);
}

}  // namespace harness::autotest::spawner_roll
