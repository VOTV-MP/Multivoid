// coop/props/prop_verb_zerog_disint.cpp -- the prop verb lane's zero-g gun and disintegrator shots on a shared prop.
//
// 0.9.0n prop_zerogun_C and prop_arirDisint_C: each shot adds a component to the physics prop it hits (comp_zerog_C, ten
// seconds of floating; comp_disintegrate_C, its dissolve along the shooter's forward and its end). On a client that ran on
// a copy the host's pose overwrote. A client's own component on a shared prop is removed when its shot returns and asked of
// the host, which adds the gun's component to its copy within 50 m: the float and the end cross as the host's pose and
// destroy. The target is any physics prop the lane keys (a prop of no family), so the family names no class.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <unordered_set>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowZerogunShot, "prop_verb_sync", L"prop_zerogun_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowDisintShot, "prop_verb_sync", L"prop_arirDisint_C", L"shoot", Declared);
constexpr int kTagZerogun = 0x5056534A, kTagDisint = 0x5056534B;  // 'PVS'

constexpr uint8_t kOpZeroG = 38, kOpDisint = 39;
constexpr float kShotReachCm = 5000.f;  // a gun's shot carries this far
constexpr float kPi = 3.14159265f;

bool g_installed = false;
bool g_settled = false;
std::unordered_set<void*> g_compsBefore;  // CLIENT: the gun's components standing before its shot

// A gun's component on its target: the class its shot adds.
const wchar_t* ShotComp(int tag) { return tag == kTagZerogun ? L"comp_zerog_C" : L"comp_disintegrate_C"; }

void ListComps(const wchar_t* cls, std::unordered_set<void*>& out) {
    out.clear();
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) out.insert(o);
}

bool DestroyComp(void* comp) {
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const cls = R::FindClass(L"ActorComponent")) s_fn = R::FindFunction(cls, L"K2_DestroyComponent");
    ue_wrap::ParamFrame f(s_fn);
    return f.valid() && f.Set<void*>(L"Object", comp) && ue_wrap::Call(comp, f);
}

// The component of class `cls` added to `actor` as the gun's own node adds it.
void* AddComp(void* actor, const wchar_t* cls) {
    static void* s_fn = nullptr;
    if (!s_fn)
        if (void* const a = R::FindClass(L"Actor")) s_fn = R::FindFunction(a, L"AddComponentByClass");
    void* const c = ue_wrap::object_index::ClassByName(cls);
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

// ---- the family's table entries ----

bool OwnsVerb(uint8_t op) { return op == kOpZeroG || op == kOpDisint; }
// Any prop the lane keys: the shot reads only its body.
bool Targets(void* prop, uint8_t op) { return OwnsVerb(op) && prop && R::IsLive(prop); }
float ReachOf(uint8_t op) { return OwnsVerb(op) ? kShotReachCm : 0.f; }

// HOST: a client's shot on a prop within the shot's reach. A zero-g shot takes no argument; a disintegrator's carries its
// push, the shooter's forward, as a yaw (arg[0]) and a pitch (arg[1]) in 256 steps each.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const bool argsOk = p.op == kOpZeroG ? !p.arg[0] && !p.arg[1] && !p.arg[2] : !p.arg[2];
    if (!argsOk) { Refuse(s, slot, eid, Why::BadOp, prop); return true; }
    if (!E::IsActorRootSimulatingPhysics(prop)) { Refuse(s, slot, eid, Why::NotNow, prop); return true; }  // no physics here
    // The gun's own component on the host's copy; a disintegrator's push along the asker's forward.
    void* const comp = AddComp(prop, p.op == kOpZeroG ? L"comp_zerog_C" : L"comp_disintegrate_C");
    if (comp && p.op == kOpDisint) {
        const float yaw = static_cast<float>(p.arg[0]) / 255.f * 2.f * kPi - kPi;
        const float pitch = static_cast<float>(p.arg[1]) / 255.f * kPi - kPi / 2.f;
        const ue_wrap::FVector v{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
        if (const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force"); off >= 0)
            std::memcpy(static_cast<char*>(comp) + off, &v, sizeof(v));
    }
    if (comp) ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's %hs on eid %u (added=%d)", static_cast<unsigned>(slot),
            p.op == kOpZeroG ? "zero-g shot" : "disintegrator shot", eid, comp ? 1 : 0);
    return true;
}

// ---- the watches ----

sg::Verdict OnGunCompPre(const sg::Call& c) {
    if (Live()) ListComps(ShotComp(c.tag), g_compsBefore);
    return sg::Verdict::Run;
}

// CLIENT: the component its shot added to a shared prop goes, and the shot is asked of the host.
void OnGunCompPost(const sg::Call& c) {
    if (!Live()) return;
    std::unordered_set<void*> now;
    ListComps(ShotComp(c.tag), now);
    for (void* comp : now) {
        if (g_compsBefore.count(comp)) continue;
        void* const owner = R::OuterOf(comp);
        if (!owner || !EidOf(owner)) continue;  // a prop of its own: its float is its own
        uint8_t a0 = 0, a1 = 0;
        if (c.tag == kTagDisint) {
            // Its push, the shooter's forward, as a yaw and a pitch in 256 steps each.
            const int32_t off = R::FindPropertyOffset(R::ClassOf(comp), L"force");
            ue_wrap::FVector v{};
            if (off >= 0) std::memcpy(&v, static_cast<const char*>(comp) + off, sizeof(v));
            const float yaw = std::atan2(v.Y, v.X), pitch = std::atan2(v.Z, std::sqrt(v.X * v.X + v.Y * v.Y));
            a0 = static_cast<uint8_t>(std::lround((yaw + kPi) / (2.f * kPi) * 255.f));
            a1 = static_cast<uint8_t>(std::lround((pitch + kPi / 2.f) / kPi * 255.f));
        }
        DestroyComp(comp);
        Ask(owner, c.tag == kTagZerogun ? kOpZeroG : kOpDisint, a0, a1);
    }
    g_compsBefore.clear();
}

const Watch kWatches[] = {
    {&kRowZerogunShot, kTagZerogun, &OnGunCompPre, &OnGunCompPost},
    {&kRowDisintShot, kTagDisint, &OnGunCompPre, &OnGunCompPost},
};
constexpr const wchar_t* kName = L"the zero-g gun and the disintegrator";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

void Reset() { g_compsBefore.clear(); }

}  // namespace

const Family kZerogDisint{.name = kName,
                          .judge = &Judge,
                          .ownsVerb = &OwnsVerb,
                          .targets = &Targets,
                          .reachOf = &ReachOf,
                          .install = &Install,
                          .settle = &Settle,
                          .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
