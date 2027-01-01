// coop/dev/arir_rep_drill.cpp -- see coop/dev/arir_rep_drill.h.

#include "coop/dev/arir_rep_drill.h"

#include "drill_creature_stage.h"  // the stage, the axe, the Ariral
#include "roll_drill_detail.h"     // the hands, the look, the fire key

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/save/save_transfer.h"
#include "coop/world/arir_rep_sync.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/puppet.h"  // DisableMovementTick
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection_props.h"  // armLength
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <sstream>
#include <string>

namespace coop::dev::arir_rep_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace N  = coop::net;
namespace PS = harness::autotest::peer_signal;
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
constexpr int   kJoinS = 600;      // the third player's join: its bound only says INVALID
constexpr const char* kThirdMark = "arrep_third_mark";  // the host's marker token the third player is to judge at
constexpr const char* kThirdHolds = "arrep_third";      // the value the third player holds then
constexpr float kSame = 0.01f;
constexpr float kBesideCm = 350.f;  // inside the swing's hearing, outside the Ariral's own reach for a player
constexpr float kFloorArmCm = 400.f;  // past the camera's height, so a swing looking down meets the floor
constexpr float kFarCm = 4000.f;
constexpr float kHearsCm = 500.f;    // how near an Ariral must be to hear a swing (arir_rep_sync, the game's own bound)
constexpr int   kBurst = 16;
constexpr int   kBurstMost = 12;    // the queue's eight, the burst's two, and what a second or two give back

float Value() {
    float v = NAN;
    RS::ReadValue(v);
    return v;
}

// ---- the guest ----

float* Arm() {
    static ue_wrap::reflection::InstanceOffset s_arm{L"armLength"};
    void* const me = coop::players::Registry::Get().Local();
    const int32_t off = me ? s_arm.Of(me) : -1;
    return off < 0 ? nullptr : reinterpret_cast<float*>(static_cast<uint8_t*>(me) + off);
}

// The fire key with the look straight down, so the swing strikes the floor and counts whatever the rule of extreme combat
// says; the arm is lengthened for the one press, since a short tool would not reach the floor. The answer is how many
// swings this machine told the host, and what the lane saw of the press: swings seen, `hit` read and its value, the
// combat flag, and the nearest Ariral copy's distance in cm (below 0 for none).
std::string Swing() {
    TU::OnGT([] {
        const FVector eye = ue_wrap::engine::GetCameraLocation();
        RD::AimAt({eye.X + 1.f, eye.Y, eye.Z - 1000.f});
    });
    RD::Settle();
    RS::Counts before, now;
    float was = 0.f;
    bool read = false, pressed = false;
    TU::OnGT([&] {
        TU::Heal();
        before = RS::Read();
        float* const arm = Arm();
        if (!arm) return;
        read = true;
        was = *arm;
        *arm = kFloorArmCm;
        pressed = RD::PressFire();
    });
    if (!read) return Bad("the arm's length does not read");
    if (pressed) RD::Settle();
    TU::OnGT([&] {
        if (float* const arm = Arm()) *arm = was;
        now = RS::Read();
    });
    if (!pressed) return Bad("the fire key's handlers did not run");
    const uint32_t seen = now.seen - before.seen;
    if (!seen) now = RS::Counts{};  // what an earlier swing read says nothing of this press
    return Ok(TU::Text("%u %u %d %d %d %.0f", now.asked - before.asked, seen, now.hitRead ? 1 : 0, now.hit ? 1 : 0,
                       now.combat ? 1 : 0, now.nearestCm));
}

std::string Forge(std::istringstream& in) {
    int n = 0, sent = 0;
    in >> n;
    TU::OnGT([&] {
        for (int i = 0; i < n; ++i)
            if (harness::session_runtime::Session().SendReliable(N::ReliableKind::AriralSwingAsk, nullptr, 0)) ++sent;
    });
    return n > 0 && sent == n ? Ok() : Bad("the asks were not all sent");
}

std::string GuestRun(int n, const std::string& command) {
    std::istringstream in(command);
    std::string word;
    in >> word;
    if (word == "value") {
        uint32_t token = 0;
        float v = NAN;
        in >> token;
        if (!TU::AwaitMark(DM::Tag::kArirRep, token)) return Bad("the host's marker never came");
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

// Both hold `want`, judged once: the guest answers behind a marker the host sends after all it had to say, so nothing is
// still on its way to it.
bool BothHold(float want, const char* what) {
    float host = NAN, guest = NAN;
    const uint32_t token = TU::Mark(DM::Tag::kArirRep);
    std::string reply;
    if (!token || !RD::Cmd(TU::Text("value %u", token), reply)) return false;
    std::istringstream(reply) >> guest;
    TU::OnGT([&] { host = Value(); });
    if (std::fabs(host - want) <= kSame && std::fabs(guest - want) <= kSame) return true;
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
    if (!BothHold(now, "the guest's own change")) return false;
    facts = TU::Text("%.2f to %.2f on both, the guest's own refused", was, now);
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
        ue_wrap::puppet::DisableMovementTick(actor);  // it stands where it is put: a following Ariral walks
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
    RS::Counts before, now;
    TU::OnGT([&] { before = RS::Read(); });
    std::string reply;
    if (!RD::Cmd("swing", reply)) return false;
    unsigned asked = 0, seen = 0;
    int hitRead = 0, hit = 0, combat = 0;
    float nearest = -1.f;
    if (!(std::istringstream(reply) >> asked >> seen >> hitRead >> hit >> combat >> nearest)) {
        TU::Invalid("the guest's swing answer did not read: %hs", reply.c_str());
        return false;
    }
    if (seen && !(nearest >= 0.f && nearest <= kHearsCm)) {
        TU::Invalid("the Ariral's copy was %.0f cm from the guest at the press (below 0: none)", nearest);
        return false;
    }
    if (!asked) {
        TU::Fail("the guest's swing told the host nothing: %u swing(s) seen, `hit` read %d value %d, combat %d, the "
                 "nearest copy %.0f cm", seen, hitRead, hit, combat, nearest);
        return false;
    }
    const auto judged = [&] {
        now = RS::Read();
        return now.swings + now.refused > before.swings + before.refused;
    };
    if (!TU::Poll("the host's word on the swing", kDecideS * 2, judged)) {
        TU::Invalid("the host never judged the swing told");
        return false;
    }
    if (now.swings == before.swings) {
        TU::Fail("the host refused the guest's swing");
        return false;
    }
    if (!BothHold(want, "the guest's swing")) return false;
    facts = TU::Text("%.2f to %.2f on both, %u told, the copy %.0f cm away", base, want, asked, nearest);
    return true;
}

// `n` swings told past the guest's own, each run or refused.
bool Judged(int n, RS::Counts& out) {
    RS::Counts before, now;
    TU::OnGT([&] { before = RS::Read(); });
    if (!RD::Cmd(TU::Text("forge %d", n))) return false;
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
    if (!eid || !Judged(1, c)) return false;  // `eid`: the Ariral stands where the leg wants it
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
    if (!Stand(kBesideCm) || !Judged(kBurst, c)) return false;
    if (c.swings < 1 || c.swings > static_cast<uint32_t>(kBurstMost)) {
        TU::Fail("of %d swings at once the host ran %u, expected 1 to %d", kBurst, c.swings, kBurstMost);
        return false;
    }
    facts = TU::Text("%u ran, %u refused", c.swings, c.refused);
    return true;
}

bool Slot2Ready() { return harness::session_runtime::Session().IsSlotWorldReady(2); }

bool Slot2Joined() {
    return Slot2Ready() && coop::prop_snapshot::IsBracketClosed(2) && !coop::join_window_baseline::IsLateWindowOpen(2);
}

// The host's value moves after it has taken the third player's world and before that player is ready in it, so only the
// join can tell it; the third player judges behind the host's marker, once its join has closed.
bool LegThird(std::string& facts) {
    if (!TU::Poll("the third player's world taken", kJoinS, [] { return coop::save_transfer::WorldTakenFor(2); })) {
        TU::Invalid("no third player asked for the world");
        return false;
    }
    bool ready = false;
    float want = NAN;
    TU::OnGT([&] {
        ready = Slot2Ready();
        want = Value() == 33.f ? -33.f : 33.f;
        if (!ready) RS::Set(want);
    });
    if (ready) {
        TU::Invalid("the third player was in the world before the value moved");
        return false;
    }
    if (!ST::GuestAlive()) return false;
    if (!TU::Poll("the guest's join closed", kJoinS, [] { return RD::GuestJoined(); })) {
        TU::Invalid("the guest's join never closed");
        return false;
    }
    if (!BothHold(want, "the staging")) return false;
    if (!TU::Poll("the third player's join closed", kJoinS, &Slot2Joined)) {
        TU::Invalid("the third player's join never closed");
        return false;
    }
    const uint32_t token = TU::Mark(DM::Tag::kArirRep);
    if (!token) return false;
    PS::Mark(kThirdMark, std::to_string(token));
    std::string held;
    if (!TU::Poll("the third player's word", kJoinS, [&] { return PS::Peek(kThirdHolds, held); })) {
        TU::Invalid("the third player never said what it holds");
        return false;
    }
    float third = NAN;
    std::istringstream(held) >> third;
    if (!(std::fabs(third - want) <= kSame)) {
        TU::Fail("the third player joined holding %.2f, the host %.2f", third, want);
        return false;
    }
    facts = TU::Text("the third player joined holding %.2f", third);
    return true;
}

// The third player runs no turns: once the host's marker is behind its join, it says what it holds.
void RunThird() {
    std::string text;
    if (!PS::WaitFor("the host's marker for the third player", kJoinS, [&] { return PS::Peek(kThirdMark, text); }))
        return;
    uint32_t token = 0;
    std::istringstream(text) >> token;
    if (!TU::AwaitMark(DM::Tag::kArirRep, token)) return;
    float v = NAN;
    TU::OnGT([&] { v = Value(); });
    UE_LOGI("arir-rep: the third player holds %.2f", v);
    PS::Mark(kThirdHolds, std::to_string(v));
}

struct Leg {
    const char* name;
    bool (*run)(std::string& facts);
};
const Leg kLegs[] = {{"value", &LegValue}, {"swing", &LegSwing}, {"notool", &LegNoTool},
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
    if (!ST::HostUp()) return;
    // The third leg acts before the guests' joins close, and waits for them itself.
    if (arm != "third") {
        if (!ST::GuestAlive()) return;
        if (!TU::Poll("the guest's join closed", 600, [] { return RD::GuestJoined(); }))
            return TU::Invalid("the guest's join never closed");
    }
    for (const Leg& leg : kLegs)
        if ((arm == leg.name || (arm == "green" && leg.run != &LegThird)) && !Run(leg)) return;
    TU::PassAll();
}

void NoRejoin() {}

// A client: the first takes the host's commands, a third player only says what its join brought it.
void RunClient() {
    if (!PS::Begin(TU::Tag())) return;
    uint8_t slot = 0;
    if (!PS::WaitFor("this guest's join complete", kJoinS, [&] {
            bool done = false;
            TU::OnGT([&] {
                done = ST::GuestReady();
                slot = coop::players::Registry::Get().LocalPeerId();
            });
            return done;
        }))
        return;
    if (slot == 2) return RunThird();
    TU::RunGuest(&ST::GuestReady, "leave", &NoRejoin, &GuestRun);
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::arir_rep_drill);
    if (arm == "off") return 0;
    TU::Open("arir-rep", "arrep");
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost(arm);
    return 0;
}

}  // namespace coop::dev::arir_rep_drill
