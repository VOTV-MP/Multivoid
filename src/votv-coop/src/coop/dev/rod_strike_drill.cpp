// coop/dev/rod_strike_drill.cpp -- see coop/dev/rod_strike_drill.h.

#include "coop/dev/rod_strike_drill.h"

#include "drill_creature_stage.h"  // HostUp, GuestAlive, GuestReady
#include "roll_drill_detail.h"     // the stand, the hands, the fire key

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/world/explosion_sync.h"
#include "coop/world/rod_strike.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/lightning_strike.h"

#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::rod_strike_drill {
namespace {

namespace N  = coop::net;
namespace OI = ue_wrap::object_index;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace RD = coop::dev::roll_drill::detail;
namespace RS = coop::rod_strike::dev;
namespace SG = ue_wrap::script_gate;
namespace TU = coop::dev::drill_turns;
using RD::Bad;
using RD::Ok;
using ue_wrap::FVector;

UE_FACT_FN(kRowStrikeBeginPlay, "dev.rod_strike_drill", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
constexpr int kWatchTag = 0x524F4444;  // 'RODD'

constexpr int   kDecideS = 10;    // the host's word on an ask that was sent, long past its budget
constexpr float kSameCm = 200.f;  // the host's trace from the guest's place meets the same ground
constexpr int   kBurst = 16;
constexpr int   kBurstMost = 14;  // the queue's eight, the burst's four, and what a second gives back

std::vector<FVector> g_strikes;  // where each strike of this world began, in order; game thread

void OnStrikePost(const SG::Call& c) {
    FVector at{};
    if (ue_wrap::lightning_strike::ReadLocation(c.object, at)) g_strikes.push_back(at);
}

bool Watch() {
    bool on = false;
    TU::OnGT([&] { on = SG::WatchName(kRowStrikeBeginPlay, kWatchTag, nullptr, &OnStrikePost); });
    return on;
}

// ---- the guest ----

// The item of class `cls` in the hand, by the row its class names.
std::string Take(const std::string& cls) {
    const std::wstring wcls(cls.begin(), cls.end());
    TU::OnGT([&] {
        void* const c = OI::ClassByName(wcls.c_str());
        void* const made = c ? R::DefaultObjectOf(c) : nullptr;
        const int32_t off = made ? R::FindPropertyOffset(c, L"name") : -1;
        if (off < 0) return;
        const std::wstring row = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(made) + off));
        coop::dev::drill_hand::TakeIntoHandNow(row.c_str(), wcls.c_str());
    });
    if (!TU::Poll("the item in the hand", RD::kStepS, [&] { return RD::ClassOf(RD::Hands().holdingActor) == wcls; }))
        return Bad("the hand never held " + cls);
    RD::Settle();
    return Ok();
}

// The look turned at the floor some metres off, and the fire key; the answer is the strike's place and how many strikes this
// world had before it.
std::string Fire() {
    FVector me{}, point{};
    bool aimed = false;
    TU::OnGT([&] {
        if (!ue_wrap::engine::TryGetActorLocation(RD::LocalPlayer(), me)) return;
        const float yaw = ue_wrap::engine::GetCameraRotation().Yaw;
        for (const float dist : {700.f, 500.f, 350.f, 250.f})
            if (!aimed) aimed = RD::ClearFloor(me, yaw, dist, point);
        if (aimed) RD::AimAt(point);
    });
    if (!aimed) return Bad("no floor in sight to aim the rod at");
    RD::Settle();
    size_t before = 0;
    bool pressed = false;
    TU::OnGT([&] {
        TU::Heal();
        before = g_strikes.size();
        pressed = RD::PressFire();
    });
    if (!pressed) return Bad("the fire key's handlers did not run");
    FVector at{};
    if (!TU::Poll("the rod's own strike", kDecideS, [&] {
            if (g_strikes.size() <= before) return false;
            at = g_strikes[before];
            return true;
        }))
        return Bad("the rod struck nothing");
    return Ok(RD::Vec(at) + " " + std::to_string(before));
}

// `n` asks in one call, past the guest's own rod.
std::string Forge(std::istringstream& in) {
    int n = 0;
    N::RodStrikeAskPayload p{};
    in >> n >> p.loc[0] >> p.loc[1] >> p.loc[2];
    int sent = 0;
    TU::OnGT([&] {
        for (int i = 0; i < n; ++i)
            if (harness::session_runtime::Session().SendReliable(N::ReliableKind::RodStrikeAsk, &p, sizeof(p))) ++sent;
    });
    return n > 0 && sent == n ? Ok() : Bad("the asks were not all sent");
}

std::string GuestRun(int n, const std::string& command) {
    std::istringstream in(command);
    std::string word;
    in >> word;
    if (word == "take") return in >> word, Take(word);
    if (word == "fire") return Fire();
    if (word == "forge") return Forge(in);
    if (word == "strikes") {
        size_t count = 0;
        TU::OnGT([&] {
            TU::Heal();
            count = g_strikes.size();
        });
        return Ok(std::to_string(count));
    }
    return RD::GuestRun(n, command);
}

// ---- the host ----

bool LegStrike(std::string& facts) {
    std::string reply;
    if (!RD::Cmd("take prop_lightningRod_C")) return false;
    size_t before = 0;
    uint32_t blasts = 0;
    TU::OnGT([&] {
        before = g_strikes.size();
        blasts = coop::explosion_sync::GetCounters().captured;
    });
    if (!RD::Cmd("fire", reply)) return false;
    std::istringstream in(reply);
    FVector seen{}, at{};
    size_t guestBefore = 0, guestNow = 0;
    if (!(in >> seen.X >> seen.Y >> seen.Z >> guestBefore)) {
        TU::Invalid("the guest's strike did not read: '%hs'", reply.c_str());
        return false;
    }
    const auto strikesThere = [&] {
        size_t n = 0;
        for (size_t i = before; i < g_strikes.size(); ++i)
            if (RD::Dist(g_strikes[i], seen) <= kSameCm) at = g_strikes[i], ++n;
        return n;
    };
    if (!TU::Poll("the host's strike", kDecideS, [&] { return strikesThere() > 0; })) {
        TU::Fail("the guest's strike at %hs never came in the host's world", RD::Vec(seen).c_str());
        return false;
    }
    RD::Settle(20);
    size_t made = 0;
    uint32_t blastsNow = 0;
    TU::OnGT([&] {
        TU::Heal();
        made = strikesThere();
        blastsNow = coop::explosion_sync::GetCounters().captured;
    });
    if (!RD::Cmd("strikes", reply)) return false;
    std::istringstream(reply) >> guestNow;
    if (made != 1 || blastsNow <= blasts) {
        TU::Fail("the host's world had %zu strikes and %u blasts of the guest's one", made, blastsNow - blasts);
        return false;
    }
    if (guestNow != guestBefore + 1) {
        TU::Fail("the guest saw %zu bolts of its one strike", guestNow - guestBefore);
        return false;
    }
    facts = TU::Text("one strike on both, %.0f cm apart, with its blast", RD::Dist(at, seen));
    return true;
}

// A point in the air some way off: a strike there harms no one.
std::string Sky() {
    FVector at = RD::Ahead(RD::H().feet, RD::H().yaw, 5000.f);
    at.Z += 3000.f;
    return RD::Vec(at);
}

// `n` asks sent past the guest's rod, each made or refused.
bool Judged(int n, const std::string& at, RS::Counts& out) {
    RS::Counts before, now;
    TU::OnGT([&] { before = RS::Read(); });
    if (!RD::Cmd(TU::Text("forge %d ", n) + at)) return false;
    const auto done = [&] {
        now = RS::Read();
        return now.made + now.refused - before.made - before.refused >= static_cast<uint32_t>(n);
    };
    if (!TU::Poll("the host's word on every ask", kDecideS * 2, done)) {
        TU::Invalid("the host made %u and refused %u of %d asks", now.made - before.made, now.refused - before.refused, n);
        return false;
    }
    out.made = now.made - before.made;
    out.refused = now.refused - before.refused;
    return true;
}

bool LegRefused(const char* item, const std::string& at, std::string& facts) {
    RS::Counts c;
    if (!RD::Cmd(std::string("take ") + item) || !Judged(1, at, c)) return false;
    if (c.made) {
        TU::Fail("the host made a strike it must refuse");
        return false;
    }
    facts = "refused";
    return true;
}

bool LegNoTool(std::string& facts) { return LegRefused("prop_crowbar_C", Sky(), facts); }
bool LegBelow(std::string& facts) { return LegRefused("prop_lightningRod_C", "0 0 -40000", facts); }

bool LegBurst(std::string& facts) {
    RS::Counts c;
    if (!RD::Cmd("take prop_lightningRod_C") || !Judged(kBurst, Sky(), c)) return false;
    if (c.made < 1 || c.made > kBurstMost) {
        TU::Fail("of %d asks at once the host made %u, expected 1 to %d", kBurst, c.made, kBurstMost);
        return false;
    }
    facts = TU::Text("%u made, %u refused", c.made, c.refused);
    return true;
}

// The same strike with a third player in the world, whose own log says whether its copy was borne.
bool LegThird(std::string& facts) {
    if (!TU::Poll("a third player in the world", 400, [] { return harness::session_runtime::Session().IsSlotWorldReady(2); })) {
        TU::Invalid("no third player came into the world");
        return false;
    }
    return LegStrike(facts);
}

struct Leg {
    const char* name;
    bool (*run)(std::string& facts);
};
const Leg kLegs[] = {{"strike", &LegStrike}, {"notool", &LegNoTool}, {"below", &LegBelow}, {"burst", &LegBurst},
                     {"third", &LegThird}};

bool Run(const Leg& leg) {
    TU::StepIs(leg.name);
    std::string facts;
    const bool passed = leg.run(facts) && !TU::Over();
    if (passed) TU::StepPassed();
    else if (!TU::Over()) TU::Invalid("the leg ended with no word");
    UE_LOGI("rod-strike: leg %hs %hs", leg.name, passed ? ("ok " + facts).c_str() : TU::Said().c_str());
    return passed;
}

void RunHost(const std::string& arm) {
    namespace ST = coop::dev::drill_stage;
    if (!PS::Begin(TU::Tag())) return;
    TU::StepIs("start");
    if (!ST::HostUp() || !ST::GuestAlive()) return;
    if (!TU::Poll("the guest's join closed", 600, [] { return RD::GuestJoined(); }))
        return TU::Invalid("the guest's join never closed");
    if (!Watch()) return TU::Invalid("the host's strikes cannot be watched");
    if (!Run({"start", &RD::LegStart})) return;
    for (const Leg& leg : kLegs)
        if ((arm == leg.name || (arm == "green" && leg.run != &LegThird)) && !Run(leg)) return;
    TU::PassAll();
}

bool Ready() { return coop::dev::drill_stage::GuestReady(); }
void NoRejoin() {}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::rod_strike_drill);
    if (arm == "off") return 0;
    TU::Open("rod-strike", "rodst");
    if (!harness::autotest::IsClientRole()) RunHost(arm);
    else if (Watch()) TU::RunGuest(&Ready, "leave", &NoRejoin, &GuestRun);
    else UE_LOGE("rod-strike: the guest's strikes cannot be watched -- it does not answer");
    return 0;
}

}  // namespace coop::dev::rod_strike_drill
