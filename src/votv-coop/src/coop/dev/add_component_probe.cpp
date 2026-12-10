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
#include <cstring>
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
// Mode 2 arms its refusal only while a gun's own body runs: the guns' left use, watched by name.
UE_FACT_FN(kRowZeroLmb, "dev.add_component_probe", L"prop_zerogun_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowDisintLmb, "dev.add_component_probe", L"prop_arirDisint_C", L"playerHandUse_LMB", Declared);
const ue_wrap::facts::Function* const kLmbRows[] = {&kRowZeroLmb, &kRowDisintLmb};
constexpr int kLmbTag = 0x41434C42;   // 'ACLB'

namespace sg = ue_wrap::script_gate;

// 1: the post hook's measure (addcomp-probe). 2: the pre hook refuses the guns' own adds (addcomp-refuse).
int Mode() {
    static const int m = static_cast<int>(coop::config::ResolveInt(::coop::config_registry::rows::probe_add_component));
    return m;
}
const char* Tag() { return Mode() == 2 ? "addcomp-refuse" : "addcomp-probe"; }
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

// Mode 2. The pre hook's parameters (their offsets in the stepped frame), the refusals it made per gun, the adds it could not
// resolve, and the control: the box's own add seen by the post hook while the box is made.
int32_t g_offTemplateName = -1, g_offTemplateContext = -1;
uint32_t g_refused[kGunCount] = {};
uint32_t g_unresolved = 0;
bool g_spawning = false;
uint32_t g_control = 0;
void* g_gunCls[kGunCount] = {};

std::wstring Name(void* o) { return o ? R::ToString(R::NameOf(o)) : std::wstring(L"-"); }
std::wstring OwnerOf(void* fn) { return fn ? Name(R::OuterOf(fn)) : std::wstring(L"-"); }

void Go(St s) {
    g_st = s;
    g_at = coop::net::NowMs();
}

bool Late(const char* why) {
    if (coop::net::NowMs() - g_at <= kBoundMs) return false;
    RV::Say(Tag(), RV::Outcome::Invalid, "%s", why);
    g_st = St::Done;
    return true;
}

void Invalid(const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(Tag(), RV::Outcome::Invalid, "%s", buf);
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
    // The control of mode 2: the box's own bytecode adds its BoxComponent as the box is made.
    if (g_spawning && OwnerOf(f.function) == L"prop_box_C") ++g_control;
    for (size_t i = 0; i < g_nSeen; ++i)
        if (g_seen[i].fn == f.function && g_seen[i].resultCls == resultCls) return;
    if (g_nSeen >= kMaxLines) return;
    g_seen[g_nSeen++] = {f.function, resultCls};
    UE_LOGI("add_component_probe: %ls.%ls added '%ls' -> %ls on %ls (route %s, code offset %d)", OwnerOf(f.function).c_str(),
            Name(f.function).c_str(), result && R::IsLive(result) ? Name(result).c_str() : L"-", Name(resultCls).c_str(),
            context && R::IsLive(context) ? R::ClassNameOf(context).c_str() : L"-", f.function == g_fn ? "ProcessEvent" : "bytecode",
            f.codeOffset);
}

// Mode 1's pre hook is installed disarmed, only to log its install verdict (a function returning an object pointer is accepted).
sg::Verdict OnPre(void*, void*, const uint8_t*) { return sg::Verdict::Run; }

// The gun (an index of kGuns) whose body the frame `fn` belongs to, or -1: the frame's class is the gun's class or below it.
int GunOfFrame(void* fn) {
    void* const owner = fn ? R::OuterOf(fn) : nullptr;
    if (!owner) return -1;
    for (size_t i = 0; i < kGunCount; ++i) {
        if (!g_gunCls[i]) g_gunCls[i] = R::FindClass(kGuns[i].cls);
        if (g_gunCls[i] && R::IsDescendantOfAny(owner, &g_gunCls[i], 1)) return static_cast<int>(i);
    }
    return -1;
}

// The component template an AddComponent names, as AActor::AddComponent finds it: the call's template context (else the actor it
// runs on) names a Blueprint class, and the class's ComponentTemplates (UBlueprintGeneratedClass::ComponentTemplates, a
// TArray<UActorComponent*>) holds the template of that name; a parent Blueprint class is asked in turn. Null when none.
void* TemplateOf(void* contextObject, const R::FName& want) {
    static int32_t s_off = -1;
    static void* s_bpgc = nullptr;   // the class object of Blueprint classes, whose property the offset is
    constexpr int32_t kMaxTemplates = 4096;
    void* cls = contextObject ? R::ClassOf(contextObject) : nullptr;
    for (int hop = 0; cls && hop < 16; ++hop, cls = R::SuperStructOf(cls)) {
        void* const kind = R::ClassOf(cls);
        if (!s_bpgc) {
            const int32_t off = kind ? R::FindPropertyOffset(kind, L"ComponentTemplates") : -1;
            if (off < 0) continue;   // a native class: no templates of its own
            s_off = off;
            s_bpgc = kind;
        }
        if (kind != s_bpgc) continue;
        void** const data = *reinterpret_cast<void** const*>(static_cast<const uint8_t*>(cls) + s_off);
        const int32_t num = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cls) + s_off + sizeof(void*));
        for (int32_t i = 0; data && i < num && i < kMaxTemplates; ++i) {
            void* const t = data[i];
            if (!t || !R::IsLive(t)) continue;
            const R::FName& n = R::NameOf(t);
            if (n.ComparisonIndex == want.ComparisonIndex && n.Number == want.Number) return t;
        }
    }
    return nullptr;
}

// Mode 2's pre hook, armed only while a gun's own body runs. It refuses what the call MEANS: the add is made from a frame of a
// gun's class and its template is that gun's component class. Any other add (another caller, or another template of the same
// body) runs.
sg::Verdict OnAddPre(void* context, void* /*source*/, const uint8_t* parms) {
    const UH::CallerFrame f = UH::CurrentCallerFrame();
    const int gun = GunOfFrame(f.function);
    if (gun < 0) return sg::Verdict::Run;
    R::FName want{};
    void* templateContext = nullptr;
    std::memcpy(&want, parms + g_offTemplateName, sizeof(want));
    std::memcpy(&templateContext, parms + g_offTemplateContext, sizeof(templateContext));
    void* const tmpl = TemplateOf(templateContext && R::IsLive(templateContext) ? templateContext : context, want);
    if (!tmpl) {
        ++g_unresolved;
        UE_LOGW("add_component_probe: the template '%ls' of an add from %ls.%ls did not resolve", R::ToString(want).c_str(),
                OwnerOf(f.function).c_str(), Name(f.function).c_str());
        return sg::Verdict::Run;
    }
    if (R::ClassNameOf(tmpl) != kGuns[gun].compCls) return sg::Verdict::Run;
    ++g_refused[gun];
    const bool refuse = !coop::config::ResolveFlag(::coop::config_registry::rows::probe_add_component_refuse_off);
    UE_LOGI("add_component_probe: %s the add of '%ls' (template class %ls) from %ls.%ls at code offset %d, context %ls",
            refuse ? "refused" : "would refuse (red arm: runs)", R::ToString(want).c_str(), kGuns[gun].compCls,
            OwnerOf(f.function).c_str(), Name(f.function).c_str(), f.codeOffset,
            templateContext && R::IsLive(templateContext) ? R::ClassNameOf(templateContext).c_str() : L"-");
    return refuse ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// A gun's own body (its left use) opens and closes the window the refusal is armed in. The post does not fire for a body the
// pre refused, and this pre never refuses.
sg::Verdict OnLmbPre(const sg::Call&) {
    UH::SetArmed(g_fn, &OnAddPre, true);
    return sg::Verdict::Run;
}
void OnLmbPost(const sg::Call&) { UH::SetArmed(g_fn, &OnAddPre, false); }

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
    const bool mode2 = Mode() == 2;
    const bool pre = UH::InstallPreHook(fn, mode2 ? &OnAddPre : &OnPre, /*armed=*/false);
    UE_LOGI("add_component_probe: pre-hook on AddComponent: %s", pre ? "installed" : "refused");
    if (!mode2) return true;
    g_offTemplateName = R::FindParamOffset(g_fn, L"TemplateName");
    g_offTemplateContext = R::FindParamOffset(g_fn, L"ComponentTemplateContext");
    if (!pre || g_offTemplateName < 0 || g_offTemplateContext < 0) {
        Invalid("the pre hook on Actor.AddComponent is not usable (installed %d, TemplateName at %d, ComponentTemplateContext at %d)",
                pre ? 1 : 0, g_offTemplateName, g_offTemplateContext);
        return true;
    }
    for (const ue_wrap::facts::Function* row : kLmbRows) {
        if (!sg::WatchName(*row, kLmbTag, &OnLmbPre, &OnLmbPost)) {
            Invalid("the script gate took no watch on a gun's playerHandUse_LMB");
            return true;
        }
    }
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

// Mode 2, the gun's press returned: the refusal held when the pre refused the gun's own add, no component of the gun's class
// stands on the box, and the control add (the box's own) was still seen by the post hook.
void JudgeRefuse(const Gun& g, size_t gun, void* box) {
    if (g_unresolved) return Invalid("%ls: %u add(s) of the gun's body named a template that did not resolve", g.cls, g_unresolved);
    const Look comp = FindComponent(box, g.compCls);
    if (comp == Look::Found) {
        RV::Say(Tag(), RV::Outcome::Fail, "%ls: %ls stands on the box after the press (the pre hook decided %u refusal(s), the post hook fired %u time(s))",
                g.cls, g.compCls, g_refused[gun], g_fired);
        g_st = St::Done;
        return;
    }
    if (comp == Look::NoClass) return Invalid("%ls: %ls could not be looked for on the box", g.cls, g.compCls);
    if (!g_refused[gun]) return Invalid("%ls: the press made no add of %ls for the pre hook to refuse", g.cls, g.compCls);
    if (!g_control) {
        RV::Say(Tag(), RV::Outcome::Fail, "%ls: the control failed, the box's own add was never seen by the post hook as it was made", g.cls);
        g_st = St::Done;
        return;
    }
    UE_LOGI("add_component_probe: %ls: %u add(s) refused, no %ls on the box, the post hook fired %u time(s) in the press, the control add "
            "seen %u time(s)", g.cls, g_refused[gun], g.compCls, g_fired, g_control);
}

// Mode 1, the gun's press returned: judged now. A FAIL or INVALID ends the probe; a gun that held moves on to the next.
void JudgePost(const Gun& g, void* box) {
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
        RV::Say(Tag(), RV::Outcome::Fail, "%ls: %ls stands on the box and the post hook on Actor.AddComponent never fired: the native seam is blind to this call",
                g.cls, g.compCls);
        g_st = St::Done;
        return;
    }
    Invalid("%ls: the press left %s and the post hook never fired", g.cls,
            comp == Look::NoClass ? "no readable component (its class is not loaded)" : "no component on the box");
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode() < 1 || !session || session->role() != coop::net::Role::Host || g_st == St::Done) return;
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
        g_control = 0;
        g_spawning = true;
        void* const box = E::SpawnActor(cls, to);
        g_spawning = false;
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
        if (Mode() == 2) {
            // The watch on the gun's body resolves once its class is loaded, which holding it did.
            sg::ResolvePendingNames();
            if (!sg::NameWatchLive(*kLmbRows[g_gun], kLmbTag)) return void(Late("the watch on the gun's left use never went live"));
        }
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
        if (Mode() == 2) JudgeRefuse(g, g_gun, box);
        else JudgePost(g, box);
        if (g_st == St::Done) return;
        E::DestroyActor(box);
        g_box.Reset();
        if (++g_gun < kGunCount) return Go(St::Spawn);
        coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        if (Mode() == 2)
            RV::Say(Tag(), RV::Outcome::Pass, "both guns' own adds were refused (%u and %u), neither component stands on its box, and the box's own add was still seen",
                    g_refused[0], g_refused[1]);
        else
            RV::Say(Tag(), RV::Outcome::Pass, "Actor.AddComponent's post hook saw both guns' calls from a frame of the gun's own class");
        g_st = St::Done;
        return;
    }
    case St::Done: return;
    }
}

}  // namespace coop::dev::add_component_probe
