// coop/dev/add_component_probe.cpp -- see coop/dev/add_component_probe.h.
//
// Every verdict is decided by an event: a gun is judged as its press returns (the add is synchronous). A bound only says INVALID.

#include "coop/dev/add_component_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aim_fan.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::add_component_probe {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace UH = ue_wrap::ufunction_hook;
namespace RV = coop::rig_verdict;
namespace CR = ue_wrap::class_resolve;
namespace P  = ue_wrap::profile;

UE_FACT_FN(kRowAddComponent, "dev.add_component_probe", L"Actor", L"AddComponent", Declared);

constexpr const char* kTag = "addcomp-probe";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";   // the control box of body_push_drill
constexpr float kAheadCm = 220.f, kRaiseCm = 60.f;
constexpr uint64_t kBoundMs = 30000;
constexpr int kInstallTries = 10;
constexpr size_t kMaxLines = 64;

struct Gun {
    const wchar_t* row;       // list_props' hand row
    const wchar_t* cls;       // the gun's class
    const wchar_t* compCls;   // the component its press leaves on what it hit
};
constexpr Gun kGuns[] = {
    {L"zerogun", L"prop_zerogun_C", L"comp_zerog_C"},
    {L"arirDisint", L"prop_arirDisint_C", L"comp_disintegrate_C"},
};
constexpr size_t kGunCount = sizeof(kGuns) / sizeof(kGuns[0]);

enum class St : uint8_t { Install, WaitWorld, Spawn, Hold, Aim, Done };

St g_st = St::Install;
uint64_t g_at = 0;
size_t g_gun = 0;
int g_tries = 0;
bool g_taken = false;
void* g_fn = nullptr;   // AddComponent's UFunction
ue_wrap::CachedObjRef g_box;
coop::director::AimFan g_fan;

// Every distinct (caller function, result class) the post hook saw, kept so each is said once.
struct Seen {
    void* fn;
    void* resultCls;
};
Seen g_seen[kMaxLines] = {};
size_t g_nSeen = 0;

// The press window: the post hook's report of the call the press made. Raw pointers, named only after the press returns.
bool g_pressing = false;
uint32_t g_fired = 0;
void* g_callerFn = nullptr;
int32_t g_callerOffset = -1;

std::wstring Name(void* o) { return o ? R::ToString(R::NameOf(o)) : std::wstring(L"-"); }
std::wstring OwnerOf(void* fn) { return fn ? Name(R::OuterOf(fn)) : std::wstring(L"-"); }

void Go(St s) {
    g_st = s;
    g_at = coop::net::NowMs();
}

bool Late(const char* why) {
    if (coop::net::NowMs() - g_at <= kBoundMs) return false;
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why);
    g_st = St::Done;
    return true;
}

void Invalid(const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, RV::Outcome::Invalid, "%s", buf);
    g_st = St::Done;
}

// ---- the hooks ----

// The post hook: every AddComponent the world makes, one line per distinct caller and result class; while a press runs the call is
// also kept for the verdict.
void OnPost(void* context, void* /*source*/, void* result) {
    const UH::CallerFrame f = UH::CurrentCallerFrame();
    void* const resultCls = result && R::IsLive(result) ? R::ClassOf(result) : nullptr;
    if (g_pressing) {
        ++g_fired;
        g_callerFn = f.function;
        g_callerOffset = f.codeOffset;
    }
    for (size_t i = 0; i < g_nSeen; ++i)
        if (g_seen[i].fn == f.function && g_seen[i].resultCls == resultCls) return;
    if (g_nSeen >= kMaxLines) return;
    g_seen[g_nSeen++] = {f.function, resultCls};
    UE_LOGI("add_component_probe: %ls.%ls added '%ls' -> %ls on %ls (route %s, code offset %d)", OwnerOf(f.function).c_str(),
            Name(f.function).c_str(), result && R::IsLive(result) ? Name(result).c_str() : L"-", Name(resultCls).c_str(),
            context && R::IsLive(context) ? R::ClassNameOf(context).c_str() : L"-", f.function == g_fn ? "ProcessEvent" : "bytecode",
            f.codeOffset);
}

// The pre hook is installed only to log its verdict: the facility refuses a function with a return value.
ue_wrap::script_gate::Verdict OnPre(void*, void*, const uint8_t*) { return ue_wrap::script_gate::Verdict::Run; }

// The row resolved, its native bit read, the post hook installed and the pre hook tried once. False while the row is not there yet.
bool InstallHooks() {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowAddComponent);
    if (!fn) return false;
    g_fn = fn.Fn();
    const bool native =
        (*reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(g_fn) + P::off::UFunction_FunctionFlags) & P::off::FUNC_Native) != 0;
    UE_LOGI("add_component_probe: Actor.AddComponent resolved (%p), %s", g_fn, native ? "a native UFunction (FUNC_Native)" : "NOT native");
    if (!native) {
        Invalid("Actor.AddComponent is not a native UFunction, so the Func patch cannot see it");
        return true;
    }
    if (!UH::InstallPostHook(fn, &OnPost)) {
        Invalid("the post hook on Actor.AddComponent did not install");
        return true;
    }
    const bool pre = UH::InstallPreHook(fn, &OnPre);
    UE_LOGI("add_component_probe: pre-hook on AddComponent: %s", pre ? "installed" : "refused (returns a value)");
    return true;
}

// ---- the press ----

enum class Look : uint8_t { NoClass, Absent, Found };

// Whether `actor` carries a component of `compCls`: the Actor's own GetComponentByClass, as the zero-g gun asks it.
Look FindComponent(void* actor, const wchar_t* compCls) {
    const CR::Resolved c = CR::ResolveClass(compCls, CR::AnyFamily(), CR::Load::Immediate);
    if (c.state != CR::ClassState::Found || !c.cls) return Look::NoClass;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"GetComponentByClass"));
    if (!f.valid() || !f.Set<void*>(L"ComponentClass", c.cls) || !ue_wrap::Call(actor, f)) return Look::NoClass;
    return f.Get<void*>(L"ReturnValue") ? Look::Found : Look::Absent;
}

bool CallLmb(void* gun, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gun), L"playerHandUse_LMB"));
    return f.valid() && f.Set<void*>(L"player", player) && ue_wrap::Call(gun, f);
}

// The gun's press returned: judged now. A FAIL or INVALID ends the probe; a gun that held moves on to the next.
void Judge(const Gun& g, void* box) {
    const std::wstring owner = OwnerOf(g_callerFn);
    if (g_fired && owner == g.cls) {
        char line[160];
        std::snprintf(line, sizeof(line), "%ls: the post hook fired %u time(s) from %ls.%ls at code offset %d", g.cls, g_fired,
                      owner.c_str(), Name(g_callerFn).c_str(), g_callerOffset);
        UE_LOGI("add_component_probe: %s", line);
        return;
    }
    if (g_fired)
        return Invalid("%ls: the post hook fired from %ls.%ls, outside the gun's own class", g.cls, owner.c_str(), Name(g_callerFn).c_str());
    const Look comp = FindComponent(box, g.compCls);
    if (comp == Look::Found) {
        RV::Say(kTag, RV::Outcome::Fail, "%ls: %ls stands on the box and the post hook on Actor.AddComponent never fired: the native seam is blind to this call",
                g.cls, g.compCls);
        g_st = St::Done;
        return;
    }
    Invalid("%ls: the press left %s and the post hook never fired", g.cls,
            comp == Look::NoClass ? "no readable component (its class is not loaded)" : "no component on the box");
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::probe_add_component);
    if (!on || !session || session->role() != coop::net::Role::Host || g_st == St::Done) return;
    void* const player = coop::players::Registry::Get().Local();
    switch (g_st) {
    case St::Install:
        if (InstallHooks()) {
            if (g_st == St::Install) Go(St::WaitWorld);
        } else if (++g_tries >= kInstallTries) {
            Invalid("Actor.AddComponent did not resolve after %d tries", kInstallTries);
        }
        return;
    case St::WaitWorld:
        // The predicate behind `rig: READY hosting`: the host says that line, never `world-ready` (a client's).
        if (!coop::host_world_settle::Settled() || !player || !R::IsLive(player)) return void(Late("the host's world never settled"));
        Go(St::Spawn);
        return;
    case St::Spawn: {
        ue_wrap::FVector at{};
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
        if (!player || !cls || !E::TryGetActorLocation(player, at)) return Invalid("the box's class or the host's pose could not be read");
        const ue_wrap::FVector fwd = E::GetActorForwardVector(player);
        const ue_wrap::FVector to{at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z + kRaiseCm};
        void* const box = E::SpawnActor(cls, to);
        if (!box) return Invalid("the box was not made");
        g_box.Set(box);
        g_fan = coop::director::AimFan();
        g_taken = false;
        UE_LOGI("add_component_probe: a box staged at (%.0f, %.0f, %.0f) for %ls", to.X, to.Y, to.Z, kGuns[g_gun].cls);
        Go(St::Hold);
        return;
    }
    case St::Hold: {
        const Gun& g = kGuns[g_gun];
        if (!g_taken) {
            g_taken = true;
            if (!coop::dev::drill_hand::TakeIntoHandNow(g.row, g.cls)) return Invalid("the hand did not take %ls", g.row);
        }
        void* const hand = coop::hand_item::LocalHandActor();
        if (!hand || R::ClassNameOf(hand) != g.cls) return void(Late("the hand never showed the gun"));
        Go(St::Aim);
        return;
    }
    case St::Aim: {
        const Gun& g = kGuns[g_gun];
        void* const box = g_box.Get();
        void* const hand = coop::hand_item::LocalHandActor();
        ue_wrap::FVector origin{}, extent{};
        if (!box || !hand || !player || !E::GetActorBounds(box, true, origin, extent))
            return Invalid("the box or the gun in hand was lost before the aim (%ls)", g.cls);
        const auto st = g_fan.Tick(player, origin, E::ReadMainPlayerHitActor(player) == box);
        if (st == coop::director::AimFan::State::Failed) {
            void* const hit = E::ReadMainPlayerHitActor(player);
            return Invalid("the look-at trace never named the box (%ls); it names %ls", g.cls, hit ? R::ClassNameOf(hit).c_str() : L"nothing");
        }
        if (st == coop::director::AimFan::State::Working) return void(Late("the aim never settled on the box"));
        g_fired = 0;
        g_callerFn = nullptr;
        g_callerOffset = -1;
        g_pressing = true;
        const bool ran = CallLmb(hand, player);
        g_pressing = false;
        if (!ran) return Invalid("%ls's playerHandUse_LMB could not be called", g.cls);
        Judge(g, box);
        if (g_st == St::Done) return;
        E::DestroyActor(box);
        g_box.Reset();
        if (++g_gun < kGunCount) return Go(St::Spawn);
        coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        RV::Say(kTag, RV::Outcome::Pass, "Actor.AddComponent's post hook saw both guns' calls from a frame of the gun's own class");
        g_st = St::Done;
        return;
    }
    case St::Done: return;
    }
}

}  // namespace coop::dev::add_component_probe
