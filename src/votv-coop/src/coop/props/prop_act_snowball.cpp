// coop/props/prop_act_snowball.cpp -- the rolling snowball: a guest's press of it is run by the host, and its size is one for
// every player.
//
// 0.9.0n. A prop_snowballRoll_C grows by its own hit as it rolls on snow, and its action 4 makes a snowman where it stands on the
// ground (snowman_C, at half its size) and destroys it, or off the ground takes 0.1 off its size. A guest's press ran on its copy
// alone, where the snowman is a birth the host has none of (coop/world/shared_births), and a prop's scale crossed only at its
// birth, a join or a drop, so each player's copy kept a size of its own. Now:
//   - a guest's action 4 is cancelled and asked (family Snowball, HostRun): the host runs the body on its own snowball, so the
//     snowman is the host's birth (coop/props/prop_act_snowman) and the snowball's end the host's destroy;
//   - the size is an aspect (family SnowballSize): the machine that moves the snowball grows it, the host or the guest that rolls
//     it, and tells it in steps of 0.01; the host judges a guest's report, and clamps one that grew faster than the game's rule
//     can. A hit on any other copy leaves its size alone.
// A snowball of no element id is that player's own and runs the game's verbs. Game thread.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace coop::prop_act_snowball {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace RQ = coop::prop_act_request;
namespace K  = coop::prop_act_kit;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowPress, "prop_act_snowball", L"prop_snowballRoll_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowHit, "prop_act_snowball", L"prop_snowballRoll_C",
           L"BndEvt__prop_snowballRoll_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
constexpr int kTagPress = 0x534E4231, kTagHit = 0x534E4232;   // "SNB1", "SNB2"

constexpr const wchar_t* kRoll = L"prop_snowballRoll_C";
constexpr uint8_t kAction = 4, kOpPress = 1;
constexpr uint8_t kSizeKind = 24;                 // the size's state kind
constexpr float kStep = 0.01f;                    // the size is told each time it passes one of these
constexpr float kMinSize = 0.01f, kMaxSize = 100.f;
// The game's rule: a hit on snow adds speed/500000 per second of frame time, speed being (the velocity of the roll) x (its spin,
// degrees per second) / 2. The bound takes a generous 15 m/s rolled without slip (the mesh's radius is 50 uu at size 1) and
// the engine's greatest spin.
constexpr float kRollSpeed = 1500.0f, kRadiusAtOne = 50.0f, kMaxSpin = 3600.0f, kDegPerRad = 57.29578f;
constexpr const char* kDeadPress = "a guest's snowman is refused by its own game, and its snowball goes on its copy alone";
constexpr const char* kDeadHit = "each player's copy of a rolling snowball keeps a size of its own";

// The drill's reds, each read once.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::snowman_ask_off);
    return s;
}
bool ClampOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::snowball_clamp_off);
    return s;
}
bool ReportOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::snowball_report_off);
    return s;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// ---- the press ----

sg::Verdict PrePress(const sg::Call& c) {
    if (!K::Linked()) return sg::Verdict::Run;
    if (K::IsHost()) return K::InHostRun() ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayInProgress()) return sg::Verdict::Cancel;
    EL::ElementId eid = EL::kInvalidId;
    if (K::ActionOf(c) != kAction || AskOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const bool ok = K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::Snowball, kOpPress);
    UE_LOGI("prop_act_snowball: CLIENT a press of eid %u asked of the host (ok=%d)", static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// HOST: a press off the ground took from the size.
void PostPress(const sg::Call& c) {
    if (K::IsHost() && c.object && R::IsLive(c.object)) coop::prop_act_state::Changed(c.object, kSizeKind);
}

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (static_cast<uint8_t>(req.verb[0]) != kOpPress || !K::ZeroFrom(req.verb, 1) || !K::IsKind(target, kRoll)) return Tally::FitFamilyArg;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Snowball), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    const K::HostRunScope running;
    void* const body = coop::prop_act_run::BodyOf(slot);   // the snowman faces as its maker does
    const bool ok = body && ue_wrap::prop_use::CallActionOptionIndex(target, body, nullptr, {}, kAction, nullptr);
    UE_LOGI("prop_act_snowball: HOST slot %u's press of eid %u ran (ok=%d)", static_cast<unsigned>(slot), req.eid, ok ? 1 : 0);
    return ok;
}

// ---- the size ----

// Whether this machine moves the snowball: its hits are the ones that grow it.
bool MovesHere(void* ball, uint32_t eid) {
    if (!K::IsHost()) return coop::props::prop_damage_gate::AuthoredHere(ball);
    return coop::prop_drive_host::ClientSyncerOf(eid) == 0 && coop::remote_prop::DrivingSlotOf(ball, 0) <= 0;
}

void* g_hitOn = nullptr;             // the snowball whose hit runs now
ue_wrap::FVector g_before{};         // its size before the hit
bool g_moves = false;                // and whether this machine moves it

sg::Verdict PreHit(const sg::Call& c) {
    g_hitOn = nullptr;
    const uint32_t eid = K::Linked() && c.object ? EidOf(c.object) : 0u;
    if (eid == 0) return sg::Verdict::Run;
    g_hitOn = c.object;
    g_moves = MovesHere(c.object, eid);
    if (!g_moves) g_before = E::GetActorScale3D(c.object);
    return sg::Verdict::Run;   // the hit's spin is each copy's own
}

void PostHit(const sg::Call& c) {
    if (!g_hitOn || c.object != g_hitOn) return;
    g_hitOn = nullptr;
    if (!R::IsLive(c.object)) return;
    if (!g_moves) {
        if (E::GetActorScale3D(c.object).X != g_before.X) E::SetActorScale3D(c.object, g_before);
    } else if (K::IsHost()) {
        coop::prop_act_state::Changed(c.object, kSizeKind);
    } else if (!ReportOff()) {
        coop::prop_act_state::Report(c.object, kSizeKind);
    }
}

bool SizeFrom(const uint8_t* buf, uint8_t len, float& v) {
    if (len != sizeof(v)) return false;
    std::memcpy(&v, buf, sizeof(v));
    return std::isfinite(v) && v >= kMinSize && v <= kMaxSize;
}

// The size is the same on the three axes: the game adds and takes one number.
bool ReadSize(void* ball, uint8_t* buf, uint8_t& len) {
    if (!K::IsKind(ball, kRoll)) return false;
    const float v = E::GetActorScale3D(ball).X;
    std::memcpy(buf, &v, sizeof(v));
    len = sizeof(v);
    float checked = 0.f;
    return SizeFrom(buf, len, checked);
}

bool WriteSize(void* ball, const uint8_t* buf, uint8_t len, bool /*join*/) {
    float v = 0.f;
    return K::IsKind(ball, kRoll) && SizeFrom(buf, len, v) && E::SetActorScale3D(ball, ue_wrap::FVector{v, v, v});
}

bool ValidSize(const uint8_t* buf, uint8_t len) {
    float v = 0.f;
    return SizeFrom(buf, len, v);
}

uint64_t SizeStep(const uint8_t* buf, uint8_t len) {
    float v = 0.f;
    return SizeFrom(buf, len, v) ? static_cast<uint64_t>(v / kStep) : 0u;
}

// The most size a ball of `size` gains in a second.
float GrowthPerSecond(float size) {
    const float spin = (std::min)(kMaxSpin, kRollSpeed / (kRadiusAtOne * size) * kDegPerRad);
    return kRollSpeed * spin / 1000000.0f;
}

// HOST: the growth each rolled snowball may still be told, a budget over time of at most one second's worth, never per report.
struct Growth {
    float left = 0.f;
    uint64_t atMs = 0;
};
std::unordered_map<uint32_t, Growth> g_growth;   // by eid

// The part of `want` the ball's budget grants now.
float TakeGrowth(uint32_t eid, float size, float want) {
    const float rate = GrowthPerSecond(size);
    const uint64_t at = N::NowMs();
    Growth& g = g_growth[eid];
    g.left = g.atMs == 0 ? rate : (std::min)(rate, g.left + rate * static_cast<float>(at - g.atMs) / 1000.0f);
    g.atMs = at;
    const float granted = (std::min)(want, g.left);
    g.left -= granted;
    return granted;
}

// HOST: a guest's report of the snowball it rolls: only its mover's, never smaller than the host's own beyond a step (only the
// press takes size, and the host runs that), and a growth past the ball's budget is clamped, its sender told what stands.
PF::Family::ReportVerdict AcceptReport(uint8_t slot, void* ball, uint8_t* buf, uint8_t len) {
    using Verdict = PF::Family::ReportVerdict;
    float v = 0.f;
    if (!K::IsKind(ball, kRoll) || !SizeFrom(buf, len, v)) return Verdict::Refused;
    const uint32_t eid = EidOf(ball);
    if (coop::prop_drive_host::ClientSyncerOf(eid) != slot && !coop::remote_prop::IsDrivenBy(ball, slot)) return Verdict::Refused;
    const float now = E::GetActorScale3D(ball).X;
    if (v < now - 2.f * kStep) return Verdict::Refused;
    bool clamped = false;
    if (v > now) {
        const float want = v - now, granted = TakeGrowth(eid, now, want);
        if (granted < want && !ClampOff()) {
            clamped = true;
            v = now + granted;
            std::memcpy(buf, &v, sizeof(v));
        }
    }
    if (!E::SetActorScale3D(ball, ue_wrap::FVector{v, v, v})) return Verdict::Refused;
    if (clamped) {
        static bool s_said = false;
        if (!s_said) UE_LOGW("prop_act_snowball: HOST slot %u's snowball grew faster than the game's rule -- clamped to %.2f "
                             "(said once)", static_cast<unsigned>(slot), v);
        s_said = true;
        coop::prop_act_state::SendStateTo(slot, ball, kSizeKind);   // the relay skips the sender
    }
    return Verdict::Relay;
}

struct Emit {
    void (*fn)(void* ctx, void* actor);
    void* ctx;
};

void SnapshotSize(void (*emit)(void* ctx, void* actor), void* ctx) {
    Emit e{emit, ctx};
    ue_wrap::world_instances::ForEach(kRoll, [](void* c, void* ball) {
        const Emit& to = *static_cast<const Emit*>(c);
        if (EidOf(ball) != 0) to.fn(to.ctx, ball);
    }, &e);
}

void OnDisconnect() {
    g_hitOn = nullptr;
    g_growth.clear();
}

// ---- the registry's entries ----

const PF::WatchDef kPressWatches[] = {{kRowPress, kTagPress, &PrePress, "a press of a rolling snowball", kDeadPress, &PostPress}};
const PF::Family kPress = {
    .id = static_cast<uint8_t>(N::PropActFamily::Snowball),
    .name = "snowball",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kPressWatches,
    .watchCount = sizeof(kPressWatches) / sizeof(kPressWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,   // a press at the use trace's length past the snowball's bounds
    .onReply = &K::OnReply,
};
const PF::Registrar kRegisterPress(kPress);

const PF::WatchDef kSizeWatches[] = {{kRowHit, kTagHit, &PreHit, "a snowball's roll", kDeadHit, &PostHit}};
const PF::Family kSize = {
    .id = static_cast<uint8_t>(N::PropActFamily::SnowballSize),
    .name = "snowball size",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .watches = kSizeWatches,
    .watchCount = sizeof(kSizeWatches) / sizeof(kSizeWatches[0]),
    .budget = {40.0f, 20.0f},   // a guest's reports, charged by prop_act_state::OnReport
    .stateKind = kSizeKind,
    .read = &ReadSize,
    .write = &WriteSize,
    .valid = &ValidSize,
    .signature = &SizeStep,
    .aspect = true,
    .snapshotVisit = &SnapshotSize,
    .acceptReport = &AcceptReport,
};
const PF::Registrar kRegisterSize(kSize);

}  // namespace
}  // namespace coop::prop_act_snowball
