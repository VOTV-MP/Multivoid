// coop/props/prop_verb_arir_crate.cpp -- the prop verb lane's arir crate (prop_arirContainer_v2_C, and its subclasses).
//
// 0.9.0n prop_arirContainer_v2_C: every use (actionOptionIndex) sparks, jerks player 0's view, drops what its user holds
// and punches them; its first use (`alarm`) sends the treehouse's tank shooter or mints an Ariral slapper 100 m off and
// sounds its alarm (`arircratealarm`) for 10 s, its end sound (`arircratealarm_s`) after.
//
// A client's first use marks its copy alarmed, so its own use runs only its sparks, its jerk of its own player's view and
// its punch, and asks the host. The host runs the alarm's part of the use without its player's parts: its slapper crosses
// as an NPC (the crate is a source row of the EX spawn catch, coop/creatures/npc_world_enum, for the host's own use too),
// and the core's sweep names `alarm` to every client, whose copy sounds it while on and plays its end sound when it stops.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace CR = ue_wrap::class_resolve;

UE_FACT_FN(kRowCrateUse, "prop_verb_sync", L"prop_arirContainer_v2_C", L"actionOptionIndex", Declared);
constexpr int kTagCrateUse = 0x50565305;  // 'PVS'

constexpr const wchar_t* kCrate = L"prop_arirContainer_v2_C";
constexpr const wchar_t* kClasses[] = {kCrate, nullptr};
constexpr uint8_t kKindCrate = 4;
constexpr uint8_t kOpAlarm = 9;
constexpr uint8_t kAlarm = 1;
constexpr float kReachCm = 400.f;
constexpr uint64_t kAlarmMs = 10000;  // an arir crate's alarm sounds this long

bool g_installed = false;
bool g_settled = false;

// HOST: the crates whose alarm sounds, and when it ends.
struct Alarm {
    void* crate;
    uint64_t until;
};
std::vector<Alarm> g_alarms;

uint8_t KindOf(void* prop) { return IsKind(prop, kCrate) ? kKindCrate : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindCrate; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    p.flags = GetBool(prop, L"alarm") ? kAlarm : 0;
    p.value = 0;
    return true;
}

// CLIENT: the host's alarm: its sound while on, its end sound when it stops.
void Write(void* prop, const N::PropVerbStatePayload& p, bool join) {
    const bool on = (p.flags & kAlarm) != 0, was = GetBool(prop, L"alarm");
    if (bool* const b = BoolAt(prop, L"alarm")) *b = on;
    Sound(prop, L"arircratealarm", on);
    if (was && !on && !join) Sound(prop, L"arircratealarm_s", true);
}

bool Valid(const N::PropVerbStatePayload& p) { return p.flags <= kAlarm && p.granted == 0 && p.value == 0; }

bool OwnsVerb(uint8_t op) { return op == kOpAlarm; }
float ReachOf(uint8_t op) { return op == kOpAlarm ? kReachCm : 0.f; }

// HOST: a client's crate alarm, as the crate's own first use runs it without its player's parts: the treehouse's tank
// shooter, else an Ariral slapper 100 m off (both cross as NPCs), then its alarm for 10 s.
void HostAlarm(void* o) {
    if (bool* const a = BoolAt(o, L"alarm")) *a = true;
    const int32_t os = R::FindPropertyOffset(R::ClassOf(o), L"slapper");
    void** const slapper = os >= 0 ? reinterpret_cast<void**>(static_cast<char*>(o) + os) : nullptr;
    if (slapper && !(*slapper && R::IsLive(*slapper))) {
        void* shooter = nullptr;
        void* const gm = Comp(o, L"gamemode");
        if (gm) {
            ue_wrap::ParamFrame k(R::FindDispatchFunctionCached(R::ClassOf(gm), L"getObjectFromKey"));
            void* tree = nullptr;
            if (k.valid() && k.Set<R::FName>(L"key", ue_wrap::fname_utils::StringToFName(L"treehouse")) && ue_wrap::Call(gm, k))
                tree = k.Get<void*>(L"output");
            if (tree && R::IsLive(tree) && IsKind(tree, L"treehouse_C")) {
                ue_wrap::ParamFrame t(R::FindDispatchFunctionCached(R::ClassOf(tree), L"tryspawntankshooter"));
                if (t.valid() && ue_wrap::Call(tree, t)) shooter = t.Get<void*>(L"output_get");
            }
        }
        if (!(shooter && R::IsLive(shooter))) {
            ue_wrap::FVector at{};
            E::TryGetActorLocation(o, at);
            const float a = static_cast<float>(N::NowMs() % 360) * 3.14159265f / 180.f;
            const ue_wrap::FVector to{at.X + 10000.f * std::cos(a), at.Y + 10000.f * std::sin(a), at.Z + 2500.f};
            const CR::Resolved r = CR::ResolveClass(L"arirSlapper_C", CR::AnyFamily(), CR::Load::Immediate);
            if (r.state == CR::ClassState::Found && r.cls) *slapper = E::SpawnActor(r.cls, to);
        }
    }
    UE_LOGI("prop_verb: HOST arir crate alarm -- its Ariral %ls",
            slapper && *slapper && R::IsLive(*slapper) ? R::ClassNameOf(*slapper).c_str() : L"(the treehouse's, or none)");
    g_alarms.push_back({o, N::NowMs() + kAlarmMs});
    Sound(o, L"arircratealarm", true);
}

// HOST: a client's first use of a crate, its sender in reach of it. The alarm takes no argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    if (p.op != kOpAlarm || p.arg[0] || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (GetBool(prop, L"alarm")) {  // alarmed already
        Refuse(s, slot, eid, Why::NotNow, prop);
        return true;
    }
    HostAlarm(prop);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's alarm of arir crate eid %u ran", static_cast<unsigned>(slot), eid);
    Changed(prop);
    return true;
}

// CLIENT: an arir crate's first use wakes its alarm, whose Ariral and sound are the host's: the copy is marked alarmed
// so its own use runs only its sparks, its jerk of this player's view and its punch, and the alarm is asked of the host.
sg::Verdict OnCrateUsePre(const sg::Call& c) {
    if (!Live() || !c.object || c.object == Applying() || !IsKind(c.object, kCrate) || GetBool(c.object, L"alarm"))
        return sg::Verdict::Run;
    if (bool* const a = BoolAt(c.object, L"alarm")) *a = true;
    Ask(c.object, kOpAlarm);
    return sg::Verdict::Run;
}

const Watch kWatches[] = {{&kRowCrateUse, kTagCrateUse, &OnCrateUsePre, nullptr}};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the arir crate");
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), L"the arir crate");
    return g_settled;
}

// HOST: each alarm's end, 10 s on: its sound off, its end sound, `alarm` cleared (named to every client).
void Tick(uint64_t nowMs) {
    if (!IsHost()) return;
    for (size_t i = 0; i < g_alarms.size();) {
        const Alarm a = g_alarms[i];
        if (nowMs < a.until) {
            ++i;
            continue;
        }
        g_alarms.erase(g_alarms.begin() + static_cast<ptrdiff_t>(i));
        if (!R::IsLive(a.crate)) continue;
        Sound(a.crate, L"arircratealarm", false);
        Sound(a.crate, L"arircratealarm_s", true);
        if (bool* const b = BoolAt(a.crate, L"alarm")) *b = false;
        Changed(a.crate);
    }
}

void Reset() { g_alarms.clear(); }

}  // namespace

const Family kArirCrate{.name = L"the arir crate",
                        .classes = kClasses,
                        .kindOf = &KindOf,
                        .ownsKind = &OwnsKind,
                        .read = &Read,
                        .write = &Write,
                        .valid = &Valid,
                        .swept = true,
                        .flagsOnly = true,
                        .judge = &Judge,
                        .ownsVerb = &OwnsVerb,
                        .reachOf = &ReachOf,
                        .install = &Install,
                        .settle = &Settle,
                        .tick = &Tick,
                        .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
