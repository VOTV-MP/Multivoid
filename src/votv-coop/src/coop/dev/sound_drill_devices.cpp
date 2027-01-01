// coop/dev/sound_drill_devices.cpp -- the sound drill's two parts whose sound is a thing's in the world that a player works
// on: client 1 repairs its copy of an ATV (the repair runs on its own machine, which sends the sound), and client 1 lights a
// grill (the host runs the ignite for it, so the host plays the sound at the grill and sends it on). Game thread.

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_state.h"
#include "coop/session/teleport_client.h"
#include "coop/world/sound_catalog.h"
#include "coop/world/sound_relay.h"
#include "drill_creature_stage.h"  // the guest's puppet and a place beside a thing (src-local)
#include "harness/autotest/peer_signal.h"
#include "sound_drill_detail.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/kitchen.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::sound_drill::detail {
namespace {

namespace A  = ue_wrap::atv;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace KM = ue_wrap::kitchen;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SC = coop::sound_catalog;
namespace SR = coop::sound_relay;
using ue_wrap::FVector;

constexpr const wchar_t* kAtv = L"ATV_C";
constexpr const wchar_t* kFixPath = L"/Game/audio/effects/car_fix.car_fix";
constexpr const wchar_t* kIgnitePath = L"/Game/audio/effects/ignite.ignite";
constexpr float kBesideCm = 180.f;   // client 1 stands this far from the ATV, and the grill from client 1
constexpr float kReachCm = 400.f;    // inside the host's reach for a sound
constexpr float kWornHealth = 50.f;
constexpr int32_t kCoals = 4;
constexpr uint64_t kTurnMs = 4000;   // a place by the ATV that client 1 did not reach: the next side is tried

int g_stage = 0;
int g_turn = 0;
uint64_t g_turnAt = 0;
ue_wrap::CachedObjRef g_thing;   // the host's ATV or grill of the part

float Apart(void* a, void* b) {
    FVector p{}, q{};
    if (!a || !b || !E::TryGetActorLocation(a, p) || !E::TryGetActorLocation(b, q)) return 1e9f;
    return std::hypot(p.X - q.X, p.Y - q.Y, p.Z - q.Z);
}

// This world's `cls` nearest `from`.
void* Nearest(const wchar_t* cls, void* from) {
    struct Best { void* from = nullptr; void* one = nullptr; float cm = 0.f; } best;
    if (!from) return nullptr;
    best.from = from;
    ue_wrap::world_instances::ForEach(
        cls,
        [](void* ctx, void* obj) {
            Best& b = *static_cast<Best*>(ctx);
            const float cm = Apart(obj, b.from);
            if (b.one && cm >= b.cm) return;
            b.one = obj;
            b.cm = cm;
        },
        &best);
    return best.one;
}

void* Me() { return coop::players::Registry::Get().Local(); }

// The first refusal a peer's sound met here in this part, or nullptr.
const char* Refused() {
    const SR::Counts c = PartCounts();
    for (int i = 0; i < static_cast<int>(SR::Refusal::kCount); ++i)
        if (c.refused[i] > 0) return SR::RefusalName(static_cast<SR::Refusal>(i));
    return nullptr;
}

// The host has played `path` once and nothing else, and client 2, where the run has one, played it too.
void JudgePlayed(const wchar_t* path, const char* what) {
    const SR::Counts c = PartCounts();
    std::string heard;
    if (c.played < 1 || (Clients() > 1 && !PS::Peek(PartMark("heard", 2).c_str(), heard))) return;
    const unsigned index = SC::IndexOf(path);
    const bool same = index && c.played == 1 && c.lastPlayed == index && (Clients() < 2 || heard == "index " + std::to_string(index));
    Decide(same ? RV::Outcome::Pass : RV::Outcome::Fail, "client 1's %s is index %u; the host played index %u (%u sound(s)) and client 2 %s",
           what, index, static_cast<unsigned>(c.lastPlayed), static_cast<unsigned>(c.played),
           Clients() > 1 ? heard.c_str() : "is not in this run");
}

// ---- repair ----------------------------------------------------------------------------------

// The host: client 1 stood beside the ATV, then its repair's sound.
void RepairHost(coop::net::Session& s) {
    void* const puppet = DS::Puppet();
    if (!puppet) return;
    if (g_stage == 0) {
        g_thing.Set(Nearest(kAtv, puppet));
        if (!g_thing.Get()) return Decide(RV::Outcome::Invalid, "the host's world has no ATV");
        g_stage = 1;
    }
    void* const atv = g_thing.Get();
    if (!atv) return Decide(RV::Outcome::Invalid, "the host's ATV went");
    if (g_stage == 1) {
        if (Apart(puppet, atv) < kReachCm) {
            g_stage = 2;
            PS::Mark(PartMark("there").c_str());
            Enter("client 1's repair");
            return;
        }
        const uint64_t now = ::GetTickCount64();
        if (now < g_turnAt) return;
        g_turnAt = now + kTurnMs;
        FVector to{};
        if (DS::PlaceAhead(atv, kBesideCm, to, static_cast<float>(90 * (g_turn++ % 4))))
            coop::teleport_client::OrderToPose(s, 1, to, {});
        return;
    }
    if (const char* const why = Refused())
        return Decide(RV::Outcome::Fail, "the host refused client 1's repair sound as '%s'", why);
    JudgePlayed(kFixPath, "repair");
}

// Client 1: its own copy of the ATV is worn, then mended by the game's own toolboxFix, which plays car_fix. The host refuses
// the repair itself, as no toolbox is held, and puts the copy's health right.
void RepairActor() {
    std::string text;
    if (g_stage != 0 || !SC::Ready() || !PS::Peek(PartMark("there").c_str(), text)) return;
    void* const atv = Nearest(kAtv, Me());
    if (!atv || Apart(atv, Me()) >= kReachCm) return;
    g_stage = 1;
    const SR::Counts before = SR::GetCounts();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(atv), L"toolboxFix"));
    const bool ran = A::SetHealth(atv, kWornHealth) && f.valid() && ue_wrap::Call(atv, f) && A::GetHealth(atv) > kWornHealth;
    const SR::Counts after = SR::GetCounts();
    UE_LOGI("%sclient 1: an ATV mended (ran=%d, played %u, sent %u)", kHead, ran ? 1 : 0,
            static_cast<unsigned>(after.playedHere - before.playedHere), static_cast<unsigned>(after.sent - before.sent));
    if (!ran) return Decide(RV::Outcome::Invalid, "client 1's toolboxFix did not mend its ATV");
    if (after.sent == before.sent) return Decide(RV::Outcome::Fail, "client 1 mended an ATV and sent no sound for it");
    Enter("the other peers playing the repair");
}

// ---- grill -----------------------------------------------------------------------------------

// The host: a grill with coals and no fire beside client 1, whose copy takes the coals before it is lit.
void GrillHost() {
    void* const puppet = DS::Puppet();
    if (!puppet) return;
    if (g_stage == 0) {
        FVector at{};
        if (!E::TryGetActorLocation(puppet, at)) return;
        g_thing.Set(ue_wrap::item_spawn::Spawn(KM::kGrillClass, {at.X + kBesideCm, at.Y, at.Z}));
        if (!g_thing.Get()) return Decide(RV::Outcome::Invalid, "the host could not spawn a grill");
        g_stage = 1;
        Enter("the grill's coals told to the clients");
        return;
    }
    void* const grill = g_thing.Get();
    KM::State state;
    if (!grill || !KM::Read(grill, state)) return Decide(RV::Outcome::Invalid, "the host's grill went");
    if (g_stage == 1) {
        if (coop::element::Registry::Get().EidForActor(grill) == coop::element::kInvalidId) return;
        if (!KM::ApplyMode(grill, kCoals) || !coop::prop_act_state::Changed(grill)) return;
        g_stage = 2;
        Enter("client 1 lighting the grill");
        return;
    }
    if (!state.active) return;
    if (PartCounts().played == 0) return Decide(RV::Outcome::Fail, "the host lit client 1's grill and played no sound at it");
    JudgePlayed(kIgnitePath, "grill");
}

// Client 1: its copy of that grill is lit by the game's own attemptIgnite, which a lighter calls; the host is asked for it.
void GrillActor() {
    if (PartCounts().played > 0)
        return Decide(RV::Outcome::Fail, "client 1 was sent its own grill's sound as another player's");
    if (g_stage != 0) return;
    void* const grill = Nearest(KM::kGrillClass, Me());
    KM::State state;
    if (!grill || Apart(grill, Me()) >= kReachCm || !KM::Read(grill, state) || state.mode != kCoals || state.active ||
        coop::element::Registry::Get().EidForActor(grill) == coop::element::kInvalidId)
        return;
    g_stage = 1;
    const bool ran = ue_wrap::component_calls::CallParamlessNamed(grill, L"attemptIgnite");
    const bool lit = KM::Read(grill, state) && state.active;
    UE_LOGI("%sclient 1: a grill's ignite called (ran=%d, lit here=%d)", kHead, ran ? 1 : 0, lit ? 1 : 0);
    if (lit) return Decide(RV::Outcome::Invalid, "client 1's grill was lit by its own machine, not asked of the host");
    Enter("the host lighting the grill");
}

}  // namespace

void BeginDevices() {
    g_thing.Set(nullptr);
    g_stage = 0;
    g_turn = 0;
    g_turnAt = 0;
}

void ActDevice(coop::net::Session& session, Arm arm, bool host) {
    if (arm == Arm::Repair) return host ? RepairHost(session) : RepairActor();
    return host ? GrillHost() : GrillActor();
}

}  // namespace coop::dev::sound_drill::detail
