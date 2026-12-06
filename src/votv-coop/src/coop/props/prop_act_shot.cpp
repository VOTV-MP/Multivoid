// coop/props/prop_act_shot.cpp -- the Shot family (207 of prop_act's registry): a client's shot, or a break, that reaches a prop far
// from the asker, run by the host.
//
// 0.9.0n. A cookinator's shot cooks the cooking food it hits (its `fired`, the food's cookItem: the raw food's end and the cooked
// one's birth). A zero-g gun's and a disintegrator's shot add a component to the physics prop they hit (comp_zerog_C, ten seconds
// of floating; comp_disintegrate_C, its dissolve along the shooter's forward and its end). A goose plush broken (a throw, a blast)
// mints 100 Rufus that run in from 150 m out. Each ran on the machine that shot or broke it: a cooked food, a float on a copy the
// host's pose overwrote, a hundred Rufus there alone. Now a client's shot is cancelled (the zero-g gun's and the disintegrator's
// own component on a shared prop removed as their shot returns) and asked (Apply::HostRun): the host cooks, adds the gun's
// component or breaks the goose on its copy, and its births, poses and destroys reach every player. The shot's reach is the
// family's: 50 m. Ported from Ghezra/Multivoid's prop verb lane.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstring>
#include <optional>
#include <unordered_set>
#include <vector>

namespace coop::prop_act_shot {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowCookinator, "prop_act_shot", L"prop_cookinator_C", L"fired", Declared);
UE_FACT_FN(kRowZerogun, "prop_act_shot", L"prop_zerogun_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowDisint, "prop_act_shot", L"prop_arirDisint_C", L"shoot", Declared);
UE_FACT_FN(kRowGoose, "prop_act_shot", L"prop_goose_C", L"broken", Declared);
constexpr int kTagCook = 0x504D5701, kTagZerog = 0x504D5702, kTagDisint = 0x504D5703, kTagGoose = 0x504D5704;   // "PMW" 1..4

// The ops (verb[0]). A disintegrator's carries its push, the shooter's forward, as a yaw (byte 1) and a pitch (byte 2) in 256
// steps each; the others carry nothing.
enum Op : uint8_t { kOpCook = 1, kOpZerog, kOpDisint, kOpGoose, kOpEnd };
constexpr const char* kOpName[] = {"", "cookinator shot", "zero-g shot", "disintegrator shot", "goose break"};
constexpr const wchar_t* kCookingFood = L"prop_cookingFood_C";
constexpr const wchar_t* kGoose = L"prop_goose_C";
constexpr const wchar_t* kZerogComp = L"comp_zerog_C";
constexpr const wchar_t* kDisintComp = L"comp_disintegrate_C";
constexpr int32_t kHitBytes = 0x100;
constexpr float kPi = 3.14159265f;
constexpr const char* kDead = "a client's shot or break of a shared prop runs on its own copy alone, and what it makes stands there";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
bool Shared(void* prop) {
    EL::ElementId eid = EL::kInvalidId;
    return PF::SharedTarget(prop, EL::ElementType::Prop, eid);
}

std::unordered_set<uint32_t> g_broken;   // HOST: the geese a client broke, so a second ask mints no second hundred
std::unordered_set<void*> g_before;      // CLIENT: the gun's components standing before its shot

// ---- the client's half ----

// A cookinator's shot at a shared cooking food is asked; a food of no element id is this client's own and cooks here.
sg::Verdict PreCook(const sg::Call& c) {
    if (!K::IsClient() || AskOff() || !c.function || !c.locals) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"hit");
    ue_wrap::hit_result::Hit hit{};
    if (off < 0 || !ue_wrap::hit_result::Parse(c.locals + off, kHitBytes, &hit) || !hit.blocking || !K::IsKind(hit.actor, kCookingFood) ||
        !Shared(hit.actor))
        return sg::Verdict::Run;
    K::Ask(hit.actor, EL::ElementType::Prop, N::PropActFamily::Shot, kOpCook);
    return sg::Verdict::Cancel;
}

// A gun's components of one class, live, from the object index (a shot's own call, never a timed path).
void ListComps(const wchar_t* cls, std::unordered_set<void*>& out) {
    out.clear();
    void* const c = OI::IsSeeded() ? OI::ClassByName(cls) : nullptr;
    if (!c) return;
    OI::ForEachInstance(
        c,
        [](void* ctx, void* o, int32_t) {
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) static_cast<std::unordered_set<void*>*>(ctx)->insert(o);
        },
        &out);
}
const wchar_t* CompOf(int tag) { return tag == kTagZerog ? kZerogComp : kDisintComp; }

sg::Verdict PreGun(const sg::Call& c) {
    if (K::IsClient() && !AskOff()) ListComps(CompOf(c.tag), g_before);
    return sg::Verdict::Run;
}

bool DestroyComp(void* comp) {
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const cls = R::FindClass(L"ActorComponent")) s_fn = R::FindFunction(cls, L"K2_DestroyComponent");
    ue_wrap::ParamFrame f(s_fn);
    return f.valid() && f.Set<void*>(L"Object", comp) && ue_wrap::Call(comp, f);
}

// CLIENT: the component the shot added to a shared prop goes, and the shot is asked of the host.
void PostGun(const sg::Call& c) {
    if (!K::IsClient() || AskOff()) return;
    std::unordered_set<void*> now;
    ListComps(CompOf(c.tag), now);
    for (void* comp : now) {
        if (g_before.count(comp)) continue;
        void* const owner = R::OuterOf(comp);
        if (!owner || !Shared(owner)) continue;   // a prop of this client's own: its float is its own
        uint8_t arg[2] = {0, 0};
        if (c.tag == kTagDisint) {
            const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force");
            ue_wrap::FVector v{};
            if (off >= 0) std::memcpy(&v, static_cast<const char*>(comp) + off, sizeof(v));
            const float yaw = std::atan2(v.Y, v.X), pitch = std::atan2(v.Z, std::sqrt(v.X * v.X + v.Y * v.Y));
            arg[0] = static_cast<uint8_t>(std::lround((yaw + kPi) / (2.f * kPi) * 255.f));
            arg[1] = static_cast<uint8_t>(std::lround((pitch + kPi / 2.f) / kPi * 255.f));
        }
        DestroyComp(comp);
        K::Ask(owner, EL::ElementType::Prop, N::PropActFamily::Shot, c.tag == kTagZerog ? kOpZerog : kOpDisint, arg,
               c.tag == kTagDisint ? sizeof(arg) : 0);
    }
    g_before.clear();
}

// A goose's break is the host's: its copy runs `broken`, and the Rufus it mints reach every player.
sg::Verdict PreGoose(const sg::Call& c) {
    if (!K::IsClient() || AskOff() || !Shared(c.object)) return sg::Verdict::Run;
    K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::Shot, kOpGoose);
    return sg::Verdict::Cancel;
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, op == kOpDisint ? 3 : 1)) return Tally::FitFamilyArg;
    if (op == kOpCook && !K::IsKind(prop, kCookingFood)) return Tally::FitFamilyArg;
    if (op == kOpGoose && !K::IsKind(prop, kGoose)) return Tally::FitFamilyArg;
    if ((op == kOpZerog || op == kOpDisint) && !E::IsActorRootSimulatingPhysics(prop)) return Tally::FitFamilyRule;   // no physics
    if (op == kOpGoose && g_broken.count(EidOf(prop))) return Tally::FitFamilyRule;   // broken already
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Shot), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The component of class `cls` added to `actor` as the gun's own node adds it.
void* AddComp(void* actor, const wchar_t* cls) {
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const a = R::FindClass(L"Actor")) s_fn = R::FindFunction(a, L"AddComponentByClass");
    void* const c = OI::ClassByName(cls);
    ue_wrap::ParamFrame f(s_fn);
    struct Xf {
        float rot[4] = {0.f, 0.f, 0.f, 1.f};
        float loc[4] = {0.f, 0.f, 0.f, 0.f};
        float scale[4] = {1.f, 1.f, 1.f, 0.f};
    } xf;
    if (!c || !f.valid() || !f.Set<void*>(L"Class", c) || !f.Set<bool>(L"bManualAttachment", false) ||
        !f.SetRaw(L"RelativeTransform", &xf, sizeof(xf)) || !f.Set<bool>(L"bDeferredFinish", false) || !ue_wrap::Call(actor, f))
        return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    bool ok = false;
    switch (op) {
    case kOpCook: K::Run0(prop, L"cookItem"); ok = true; break;   // the cooked food is the host's birth
    case kOpZerog:
    case kOpDisint: {
        void* const comp = AddComp(prop, op == kOpZerog ? kZerogComp : kDisintComp);
        if (comp && op == kOpDisint) {
            const float yaw = static_cast<float>(static_cast<uint8_t>(req.verb[1])) / 255.f * 2.f * kPi - kPi;
            const float pitch = static_cast<float>(static_cast<uint8_t>(req.verb[2])) / 255.f * kPi - kPi / 2.f;
            const ue_wrap::FVector v{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
            if (const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force"); off >= 0)
                std::memcpy(static_cast<char*>(comp) + off, &v, sizeof(v));
        }
        ok = comp != nullptr;
        break;
    }
    case kOpGoose:
        // Its own break: the 100 Rufus are host births, mirrored on every peer. The goose's end is the asker's destroy.
        g_broken.insert(EidOf(prop));
        K::Run0(prop, L"broken");
        ok = true;
        break;
    default: break;
    }
    UE_LOGI("prop_act_shot: HOST slot %u's %s of eid %u ran (ok=%d)", static_cast<unsigned>(slot), op < kOpEnd ? kOpName[op] : "?",
            EidOf(prop), ok ? 1 : 0);
    return ok;
}

void OnDisconnect() {
    g_broken.clear();
    g_before.clear();
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowCookinator, kTagCook, &PreCook, "cookinator shot", kDead},
    {kRowZerogun, kTagZerog, &PreGun, "zero-g shot", kDead, &PostGun},
    {kRowDisint, kTagDisint, &PreGun, "disintegrator shot", kDead, &PostGun},
    {kRowGoose, kTagGoose, &PreGoose, "goose break", kDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Shot),
    .name = "shot",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    // A gun's shot carries 50 m (a cookinator's 30); a goose breaks where a throw or a blast left it, near its breaker.
    .reachUU = 5000.0f,
    .ignoresHold = true,   // a shot does not take its prop from whoever holds it
    .onReply = &K::OnReply,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_shot
