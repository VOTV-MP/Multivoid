// coop/dev/arir_rep_drill.cpp -- see coop/dev/arir_rep_drill.h.

#include "coop/dev/arir_rep_drill.h"

#include "drill_creature_stage.h"  // the stage, the axe, the Ariral
#include "roll_drill_detail.h"     // the hands, the look, the fire key

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/sleep_sync.h"
#include "coop/world/arir_rep_sync.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <sstream>
#include <string>

namespace coop::dev::arir_rep_drill {
namespace {

namespace N  = coop::net;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace RD = coop::dev::roll_drill::detail;
namespace RS = coop::arir_rep_sync::dev;
namespace ST = coop::dev::drill_stage;
namespace TU = coop::dev::drill_turns;
using RD::Bad;
using RD::Ok;
using ue_wrap::FVector;

constexpr const wchar_t* kFollower = ue_wrap::profile::name::NpcClass_ArirFollower;
constexpr wchar_t kFollowerPath[] = L"/Game/objects/npc/npc_arirFollower.npc_arirFollower_C";
constexpr int   kDecideS = 10;     // the host's word on what was sent
constexpr float kSame = 0.01f;
constexpr float kBesideCm = 350.f;  // inside the swing's hearing, outside the Ariral's own reach for a player
constexpr float kFarCm = 4000.f;
constexpr float kTiredNeed = 20.f;
constexpr int   kBurst = 16;
constexpr int   kBurstMost = 14;    // the queue's eight, the burst's four, and what a second gives back

float Value() {
    float v = NAN;
    RS::ReadValue(v);
    return v;
}

// ---- the guest ----

std::string Rest() {
    bool slept = false;
    TU::OnGT([&] {
        TU::Heal();
        ue_wrap::vitals::Write(ue_wrap::vitals::Field::Sleep, kTiredNeed);
        slept = ue_wrap::sleep::CallSleepBedless();
    });
    if (!slept) return Bad("the game's sleep did not run");
    if (!TU::Poll("this player asleep", RD::kStepS, [] { return ue_wrap::sleep::IsSleeping(); }))
        return Bad("this player never slept");
    return Ok();
}

std::string Wake() {
    bool ran = false;
    TU::OnGT([&] {
        void* const gm = ue_wrap::world_singleton::Gamemode();
        ue_wrap::ParamFrame f(gm ? R::FindDispatchFunctionCached(R::ClassOf(gm), L"wakeup") : nullptr);
        ran = f.valid() && ue_wrap::sleep::IsSleeping() && ue_wrap::Call(gm, f);
    });
    if (!ran) return Bad("the game's wakeup did not run on a sleeper");
    if (!TU::Poll("this player awake", RD::kStepS, [] { return !ue_wrap::sleep::IsSleeping(); }))
        return Bad("this player never woke");
    return Ok();
}

// The fire key with the look turned away from the Ariral, so the swing strikes nothing. The answer is how many swings
// this machine told the host.
std::string Swing() {
    TU::OnGT([] {
        void* const copy = ST::MirrorOf(kFollower);
        FVector at{};
        const FVector eye = ue_wrap::engine::GetCameraLocation();
        if (copy && ue_wrap::engine::TryGetActorLocation(copy, at))
            RD::AimAt({2.f * eye.X - at.X, 2.f * eye.Y - at.Y, eye.Z + 200.f});
    });
    RD::Settle();
    uint32_t before = 0;
    bool pressed = false;
    TU::OnGT([&] {
        TU::Heal();
        before = RS::Read().asked;
        pressed = RD::PressFire();
    });
    if (!pressed) return Bad("the fire key's handlers did not run");
    RD::Settle();
    uint32_t asked = 0;
    TU::OnGT([&] { asked = RS::Read().asked - before; });
    return Ok(std::to_string(asked));
}

std::string Forge(std::istringstream& in) {
    int n = 0, sent = 0;
    N::AriralSwingAskPayload p{};
    in >> n >> p.elementId;
    TU::OnGT([&] {
        for (int i = 0; i < n; ++i)
            if (harness::session_runtime::Session().SendReliable(N::ReliableKind::AriralSwingAsk, &p, sizeof(p))) ++sent;
    });
    return n > 0 && sent == n ? Ok() : Bad("the asks were not all sent");
}

std::string GuestRun(int n, const std::string& command) {
    std::istringstream in(command);
    std::string word;
    in >> word;
    if (word == "value") {
        float v = NAN;
        TU::OnGT([&] { v = Value(); });
        return std::isnan(v) ? Bad("the reputation does not read") : Ok(std::to_string(v));
    }
    if (word == "add") {
        float amount = 0.f;
        bool ran = false;
        in >> amount;
        TU::OnGT([&] { ran = RS::Add(amount); });
        return ran ? Ok() : Bad("addAriralRep did not run");
    }
    if (word == "rest") return Rest();
    if (word == "wake") return Wake();
    if (word == "swing") return Swing();
    if (word == "mirror")
        return TU::Poll("the Ariral's copy", RD::kStepS, [] { return ST::MirrorOf(kFollower) != nullptr; })
                   ? Ok()
                   : Bad("no copy of the Ariral stands here");
    if (word == "forge") return Forge(in);
    const std::string stage = ST::GuestCommand(command);
    return stage.empty() ? RD::GuestRun(n, command) : stage;
}

// ---- the host ----

// Both hold `want` within the bound.
bool BothHold(float want, const char* what) {
    float host = NAN, guest = NAN;
    for (int i = 0; i < kDecideS; ++i) {
        std::string reply;
        if (!RD::Cmd("value", reply)) return false;
        std::istringstream(reply) >> guest;
        TU::OnGT([&] { host = Value(); });
        if (std::fabs(host - want) <= kSame && std::fabs(guest - want) <= kSame) return true;
        ::Sleep(500);
    }
    TU::Fail("after %s the host holds %.2f and the guest %.2f, expected %.2f", what, host, guest, want);
    return false;
}

// What the game's own `amount` makes of `base` on this machine, then undone, so both start from `base`.
bool Measure(float base, float amount, float& after) {
    bool ok = false;
    TU::OnGT([&] {
        if (!RS::Set(base) || !RS::Add(amount)) return;
        after = Value();
        ok = RS::Set(base);
    });
    if (ok && std::fabs(after - base) > kSame) return BothHold(base, "the staging");
    TU::Invalid("a change of %+.0f from %.2f did not measure", amount, base);
    return false;
}

bool LegValue(std::string& facts) {
    float was = NAN, now = NAN;
    TU::OnGT([&] {
        was = Value();
        RS::Add(was > 0.f ? -7.f : 7.f);
        now = Value();
    });
    if (!(std::fabs(now - was) > kSame)) {
        TU::Invalid("the host's own change moved nothing: %.2f", was);
        return false;
    }
    if (!BothHold(now, "the host's change") || !RD::Cmd(now > 0.f ? "add -20" : "add 20")) return false;
    RD::Settle(20);
    if (!BothHold(now, "the guest's own change")) return false;
    facts = TU::Text("%.2f to %.2f on both, the guest's own refused", was, now);
    return true;
}

bool LegWake(std::string& facts) {
    constexpr float base = 85.f;  // the scale's top end, where a wake gives
    float want = NAN;
    if (!Measure(base, 5.f, want) || !RD::Cmd("rest")) return false;
    if (!TU::Poll("the guest's rest seen here", 30, [] {
            return coop::sleep_sync::PeerState(1) == N::SleepPeerState::Resting;
        })) {
        TU::Invalid("the host never saw the guest rest");
        return false;
    }
    if (!RD::Cmd("wake")) return false;
    if (!TU::Poll("the guest's wake seen here", 30, [] { return coop::sleep_sync::PeerState(1) == N::SleepPeerState::Awake; })) {
        TU::Invalid("the host never saw the guest wake");
        return false;
    }
    if (!BothHold(want, "the guest's wake")) return false;
    facts = TU::Text("%.2f to %.2f on both", base, want);
    return true;
}

ue_wrap::CachedObjRef g_ariral;

// The one Ariral, `cm` behind the guest, held there; its element id, 0 when it stands nowhere.
uint32_t Stand(float cm) {
    uint32_t eid = 0;
    TU::OnGT([&] {
        FVector at{};
        if (!ST::PlaceAhead(ST::Puppet(), cm, at, 180.f)) return;
        void* actor = g_ariral.Get();
        if (!actor) {
            if (!ST::StandAt(kFollower, kFollowerPath, at, actor)) return;
            g_ariral.Set(actor);
        } else if (!ue_wrap::engine::SetActorLocation(actor, at)) {
            return;
        }
        eid = RD::EidOf(actor);
    });
    if (!eid) TU::Invalid("the following Ariral does not stand %.0f cm from the guest", cm);
    return eid;
}

bool Axe() {
    bool held = false;
    TU::OnGT([&] { held = coop::hand_item::HeldItem(1) == ST::kAxeItem; });
    if (held) return true;  // an axe taken over the one held is announced with no item name
    if (!RD::Cmd("guard") || !RD::Cmd("axe")) return false;
    if (TU::Poll("the guest's axe seen here", 30, [] { return coop::hand_item::HeldItem(1) == ST::kAxeItem; })) return true;
    TU::Invalid("the host never saw the axe in the guest's hand");
    return false;
}

bool LegSwing(std::string& facts) {
    constexpr float base = 20.f;
    float want = NAN;
    if (!Measure(base, -2.f, want) || !Stand(kBesideCm) || !Axe() || !RD::Cmd("mirror") || !Stand(kBesideCm)) return false;
    RD::Settle(5);
    std::string reply;
    if (!RD::Cmd("swing", reply) || !BothHold(want, "the guest's swing")) return false;
    facts = TU::Text("%.2f to %.2f on both, %hs told", base, want, reply.c_str());
    return true;
}

// `n` swings told past the guest's own, each run or refused.
bool Judged(int n, uint32_t eid, RS::Counts& out) {
    RS::Counts before, now;
    TU::OnGT([&] { before = RS::Read(); });
    if (!RD::Cmd(TU::Text("forge %d %u", n, eid))) return false;
    const auto done = [&] {
        now = RS::Read();
        return now.swings + now.refused - before.swings - before.refused >= static_cast<uint32_t>(n);
    };
    if (!TU::Poll("the host's word on every swing", kDecideS * 2, done)) {
        TU::Invalid("the host ran %u and refused %u of %d", now.swings - before.swings, now.refused - before.refused, n);
        return false;
    }
    out.swings = now.swings - before.swings;
    out.refused = now.refused - before.refused;
    return true;
}

bool Refused(uint32_t eid, std::string& facts) {
    RS::Counts c;
    if (!eid || !Judged(1, eid, c)) return false;
    if (c.swings) {
        TU::Fail("the host ran a swing it must refuse");
        return false;
    }
    facts = "refused";
    return true;
}

bool LegNoTool(std::string& facts) {
    if (!RD::Cmd("empty")) return false;
    if (!TU::Poll("the guest's empty hand seen here", 30, [] { return coop::hand_item::HeldItem(1).empty(); })) {
        TU::Invalid("the host never saw the guest's hand empty");
        return false;
    }
    return Refused(Stand(kBesideCm), facts);
}

bool LegFar(std::string& facts) { return Axe() && Refused(Stand(kFarCm), facts); }

bool LegBurst(std::string& facts) {
    RS::Counts c;
    if (!Axe()) return false;
    const uint32_t eid = Stand(kBesideCm);
    if (!eid || !Judged(kBurst, eid, c)) return false;
    if (c.swings < 1 || c.swings > static_cast<uint32_t>(kBurstMost)) {
        TU::Fail("of %d swings at once the host ran %u, expected 1 to %d", kBurst, c.swings, kBurstMost);
        return false;
    }
    facts = TU::Text("%u ran, %u refused", c.swings, c.refused);
    return true;
}

// The host's value moves while no third player is there yet, so only the join can tell it.
bool LegThird(std::string& facts) {
    float now = NAN;
    TU::OnGT([] { RS::Set(33.f); });
    if (!BothHold(33.f, "the staging")) return false;
    if (!TU::Poll("a third player in the world", 400, [] { return harness::session_runtime::Session().IsSlotWorldReady(2); })) {
        TU::Invalid("no third player came into the world");
        return false;
    }
    RD::Settle(50);
    TU::OnGT([&] { now = Value(); });
    facts = TU::Text("the third player joined at %.2f", now);
    return true;
}

struct Leg {
    const char* name;
    bool (*run)(std::string& facts);
};
const Leg kLegs[] = {{"value", &LegValue}, {"wake", &LegWake}, {"swing", &LegSwing}, {"notool", &LegNoTool},
                     {"far", &LegFar},     {"burst", &LegBurst}, {"third", &LegThird}};

bool Run(const Leg& leg) {
    TU::StepIs(leg.name);
    std::string facts;
    const bool passed = leg.run(facts) && !TU::Over();
    if (passed) TU::StepPassed();
    else if (!TU::Over()) TU::Invalid("the leg ended with no word");
    UE_LOGI("arir-rep: leg %hs %hs", leg.name, passed ? ("ok " + facts).c_str() : TU::Said().c_str());
    return passed;
}

void RunHost(const std::string& arm) {
    if (!PS::Begin(TU::Tag())) return;
    TU::StepIs("start");
    if (!ST::HostUp() || !ST::GuestAlive()) return;
    if (!TU::Poll("the guest's join closed", 600, [] { return RD::GuestJoined(); }))
        return TU::Invalid("the guest's join never closed");
    for (const Leg& leg : kLegs)
        if ((arm == leg.name || (arm == "green" && leg.run != &LegThird)) && !Run(leg)) return;
    TU::PassAll();
}

void NoRejoin() {}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::arir_rep_drill);
    if (arm == "off") return 0;
    TU::Open("arir-rep", "arrep");
    if (harness::autotest::IsClientRole()) TU::RunGuest(&ST::GuestReady, "leave", &NoRejoin, &GuestRun);
    else RunHost(arm);
    return 0;
}

}  // namespace coop::dev::arir_rep_drill
