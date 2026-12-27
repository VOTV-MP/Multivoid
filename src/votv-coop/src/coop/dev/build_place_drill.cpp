// coop/dev/build_place_drill.cpp -- the build place drill's thread and the host's legs; see coop/dev/build_place_drill.h.

#include "coop/dev/build_place_drill.h"

#include "build_place_drill_detail.h"
#include "drill_creature_stage.h"  // HostUp, GuestAlive, GuestReady

#include "coop/building/build_place.h"
#include "coop/building/building_adopt.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <iterator>
#include <sstream>

namespace coop::dev::build_place_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RD = coop::dev::roll_drill::detail;
namespace TU = coop::dev::drill_turns;
namespace BP = coop::build_place::dev;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
using coop::net::BuildPlaceReason;
using ue_wrap::FVector;

constexpr int kDecideS = 10;       // the host's word on an ask that was sent, long past its budget
constexpr const char* kTag = "build-place";

struct Tally {
    size_t pieces = 0;
    int loose = 0;
    uint32_t asked = 0;
};

struct Before {
    std::vector<void*> pieces;
    int loose = 0;
    BP::Counts counts;
    Tally guest;
};

bool GuestTally(Tally& out) {
    std::string reply;
    if (!RD::Cmd("tally", reply)) return false;
    std::istringstream in(reply);
    if (in >> out.pieces >> out.loose >> out.asked) return true;
    TU::Invalid("the guest's tally did not read: '%hs'", reply.c_str());
    return false;
}

bool Look(Before& b) {
    bool walked = false;
    TU::OnGT([&] {
        walked = detail::Pieces(b.pieces);
        b.loose = detail::LooseNails();
        b.counts = BP::Read();
    });
    if (!walked) TU::Invalid("the host's pieces could not be walked");
    return walked && GuestTally(b.guest);
}

std::vector<void*> NewSince(const Before& b) {
    std::vector<void*> now, out;
    if (detail::Pieces(now))
        for (void* p : now)
            if (std::find(b.pieces.begin(), b.pieces.end(), p) == b.pieces.end()) out.push_back(p);
    return out;
}

// The host's word on one ask: made, or refused with its reason. False when neither came.
bool Decided(const Before& b, bool& made, int& reason) {
    made = false;
    reason = -1;
    return TU::Poll("the host's word on the ask", kDecideS, [&] {
        const BP::Counts now = BP::Read();
        made = now.made > b.counts.made;
        if (now.refused > b.counts.refused) reason = now.reason;
        return made || reason >= 0;
    });
}

// One piece of `cls` more on both peers, the host's within `near` of `want` when given, and as many loose nails as before.
bool JudgeMade(const Before& b, const char* cls, const FVector* want, uint32_t& eid, std::string& facts) {
    bool made = false;
    int reason = -1;
    if (!Decided(b, made, reason)) {
        Tally now;
        if (!GuestTally(now)) return false;
        if (now.pieces > b.guest.pieces) TU::Fail("the guest's %hs stands on its machine alone, the host was never asked", cls);
        else TU::Invalid("the guest's tool made nothing and asked for nothing (asked %u, before %u)", now.asked, b.guest.asked);
        return false;
    }
    if (!made) {
        TU::Fail("the host refused the guest's %hs, reason %d", cls, reason);
        return false;
    }
    FVector at{};
    std::wstring got;
    size_t births = 0;
    TU::Poll("the host's piece with an element id", kDecideS, [&] {
        const std::vector<void*> fresh = NewSince(b);
        births = fresh.size();
        if (births != 1) return false;
        eid = RD::EidOf(fresh[0]);
        got = RD::ClassOf(fresh[0]);
        return eid != 0 && E::TryGetActorLocation(fresh[0], at);
    });
    if (births != 1 || !eid) {
        TU::Fail("the host holds %zu new pieces after the guest's %hs, expected one", births, cls);
        return false;
    }
    if (std::string(got.begin(), got.end()) != cls) {
        TU::Fail("the host made a %ls, not a %hs", got.c_str(), cls);
        return false;
    }
    if (want && RD::Dist(at, *want) > 2.f) {
        TU::Fail("the host's %hs stands %.1f cm from the guest's preview", cls, RD::Dist(at, *want));
        return false;
    }
    if (!RD::Cmd(TU::Text("stands %u %s ", eid, cls) + RD::Vec(at))) return false;
    Tally now;
    int loose = 0;
    if (!GuestTally(now)) return false;
    TU::OnGT([&] { loose = detail::LooseNails(); });
    if (now.pieces != b.guest.pieces + 1 || now.loose != b.guest.loose || loose != b.loose) {
        TU::Fail("the guest holds %zu pieces from %zu; loose nails %d from %d there, %d from %d on the host", now.pieces,
                 b.guest.pieces, now.loose, b.guest.loose, loose, b.loose);
        return false;
    }
    facts = TU::Text("one %s on both, eid %u at ", cls, eid) + RD::Vec(at);
    return true;
}

bool JudgeRefused(const Before& b, BuildPlaceReason want, int looseMore, std::string& facts) {
    bool made = false;
    int reason = -1;
    if (!Decided(b, made, reason)) {
        TU::Invalid("the host said no word on the ask");
        return false;
    }
    RD::Settle();
    size_t births = 0;
    int loose = 0;
    TU::OnGT([&] {
        births = NewSince(b).size();
        loose = detail::LooseNails();
    });
    if (made || births || reason != static_cast<int>(want) || loose != b.loose + looseMore) {
        TU::Fail("expected a refusal with reason %d: made %d, reason %d, new pieces %zu, loose nails %d from %d",
                 static_cast<int>(want), made ? 1 : 0, reason, births, loose, b.loose);
        return false;
    }
    facts = TU::Text("refused, reason %d, nothing made", reason);
    return true;
}

// ---- the legs ----

uint32_t g_wall = 0;   // the wall leg's wall, for the dismantle leg

bool LegWall(std::string& facts) {
    Before b;
    std::string reply;
    if (!RD::Cmd("tool prop_wallbuilder_C") || !Look(b) || !RD::Cmd("wall", reply)) return false;
    std::istringstream in(reply);
    FVector at{};
    if (!(in >> at.X >> at.Y >> at.Z)) {
        TU::Invalid("the guest's preview did not read: '%hs'", reply.c_str());
        return false;
    }
    return JudgeMade(b, "customWall_unfinished_C", &at, g_wall, facts);
}

bool LegDismantle(std::string& facts) {
    std::string made;
    if (!g_wall && !LegWall(made)) return false;
    Before b;
    if (!RD::Cmd("tool prop_wallbuilder_C") || !Look(b) || !RD::Cmd("dismantle " + std::to_string(g_wall))) return false;
    if (!TU::Poll("the host's wall gone", kDecideS, [&] { return RD::PieceActor(g_wall) == nullptr; })) {
        TU::Fail("the host's unfinished wall still stands after the guest's run and press");
        return false;
    }
    if (!RD::Cmd("pgone " + std::to_string(g_wall))) return false;
    g_wall = 0;
    facts = "gone on both";
    return true;
}

// A finished wall of the host's before the guest, `up` cm over the floor, its element id told to both.
void* StandWall(float dist, float up, uint32_t& eid) {
    void* wall = nullptr;
    TU::OnGT([&] {
        FVector floor{};
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/customWall.customWall_C");
        const FVector scale{0.4f, 0.4f, 0.4f};
        if (!cls || !RD::FloorAt(RD::H().feet, RD::H().yaw, dist, floor)) return;
        const FVector at{floor.X, floor.Y, floor.Z + up};
        wall = E::BeginDeferredSpawn(cls, at, {}, 1, &scale);
        if (wall && !E::FinishDeferredSpawn(wall, at, {}, &scale)) wall = nullptr;
    });
    if (wall && TU::Poll("the host's wall with an element id", RD::kStepS, [&] { return (eid = RD::EidOf(wall)) != 0; })) return wall;
    TU::Invalid("the host's wall could not be stood");
    return nullptr;
}

bool LegFix(std::string& facts) {
    uint32_t eid = 0;
    float hurt = 0.f, now = 0.f;
    void* const wall = StandWall(110.f, 20.f, eid);
    if (!wall) return false;
    bool ran = false;
    TU::OnGT([&] {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(wall), L"damage"));
        ran = f.valid() && f.Set<float>(L"damage", 30.f) && ue_wrap::Call(wall, f) && detail::ReadFloat(wall, L"health", hurt);
    });
    if (!ran) {
        TU::Invalid("the host's wall could not be damaged");
        return false;
    }
    const std::string id = std::to_string(eid);
    if (!RD::Cmd(TU::Text("health %u %.2f", eid, hurt)) || !RD::Cmd("tool prop_wallfixer_C") || !RD::Cmd("fix " + id)) return false;
    if (!TU::Poll("the host's wall mended", kDecideS, [&] { return detail::ReadFloat(wall, L"health", now) && now > hurt + 1.f; })) {
        TU::Fail("the host's wall has health %.1f after the guest's wallfixer, %.1f before", now, hurt);
        return false;
    }
    RD::Settle();
    TU::OnGT([&] { detail::ReadFloat(wall, L"health", now); });
    if (!RD::Cmd(TU::Text("health %u %.2f", eid, now))) return false;
    TU::OnGT([&] { E::DestroyActor(wall); });
    facts = TU::Text("health %.1f to %.1f on both", hurt, now);
    return RD::Cmd("pgone " + id);
}

// A nail's end between two legs, with no loose nail dropped, so that the next one's aim meets the floor.
bool Clear(uint32_t eid) {
    TU::OnGT([&] {
        void* const p = RD::PieceActor(eid);
        const int32_t drop = p ? R::FindPropertyOffset(R::ClassOf(p), L"naildrop") : -1;
        if (drop >= 0) *reinterpret_cast<void**>(static_cast<uint8_t*>(p) + drop) = nullptr;
        if (p) E::DestroyActor(p);
    });
    return RD::Cmd("pgone " + std::to_string(eid));
}

bool NailLeg(const char* tool, const char* use, const char* cls, std::string& facts) {
    Before b;
    uint32_t eid = 0;
    return RD::Cmd(std::string("tool ") + tool) && Look(b) && RD::Cmd(use) && JudgeMade(b, cls, nullptr, eid, facts) && Clear(eid);
}

// A prop of the host's on the floor by the guest, its element id told to both.
void* Stand(const wchar_t* path, float angle, float dist, uint32_t& eid) {
    void* actor = nullptr;
    TU::OnGT([&] {
        FVector floor{};
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
        if (cls && RD::FloorAt(RD::H().feet, RD::H().yaw + angle, dist, floor))
            actor = E::SpawnActor(cls, {floor.X, floor.Y, floor.Z + 20.f});
    });
    if (actor && TU::Poll("the host's prop with an element id", RD::kStepS, [&] { return (eid = RD::EidOf(actor)) != 0; })) return actor;
    TU::Invalid("the host's prop could not be stood");
    return nullptr;
}

bool PocketNail() {
    uint32_t eid = 0;
    return Stand(L"/Game/objects/prop_nail.prop_nail_C", 60.f, 120.f, eid) && RD::Cmd("pocket " + std::to_string(eid));
}

bool LegNail(std::string& facts) { return NailLeg("prop_nail_C", "use", "nail_C", facts); }
bool LegPin(std::string& facts) { return NailLeg("prop_pin_C", "useright", "nail_pin_C", facts); }
bool LegGun(std::string& facts) { return PocketNail() && NailLeg("prop_nailgun_C", "useright", "nail_C", facts); }
bool LegHammer(std::string& facts) {   // into a wall before the guest's face
    uint32_t eid = 0;
    if (!PocketNail() || !StandWall(80.f, 130.f, eid)) return false;
    return NailLeg("prop_hammer_C", ("swing " + std::to_string(eid)).c_str(), "nail_C", facts) && Clear(eid);
}

// The floor under a point by the guest, for a nail sent past its tools: the words of `forge` for one driven straight down.
std::string ForgeAt(coop::net::BuildPlaceVerb verb, float dist) {
    FVector floor{};
    TU::OnGT([&] { RD::FloorAt(RD::H().feet, RD::H().yaw, dist < 200.f ? dist : 100.f, floor); });
    if (dist >= 200.f) floor = RD::Ahead(floor, RD::H().yaw, dist);
    floor.Z += 1.f;
    return TU::Text("forge %d 0 ", static_cast<int>(verb)) + RD::Vec(floor) + " -90 0 0";
}

bool LegSwitch(std::string& facts) {
    Before b;
    uint32_t eid = 0;
    if (!RD::Cmd("tool prop_nailgun_C") || !RD::Cmd("empty")) return false;
    RD::Settle(20);
    return Look(b) && RD::Cmd(ForgeAt(coop::net::BuildPlaceVerb::GunNail, 100.f)) && JudgeMade(b, "nail_C", nullptr, eid, facts) &&
           Clear(eid);
}

bool LegHeld(std::string& facts) {
    uint32_t eid = 0;
    void* const box = Stand(L"/Game/objects/prop_box.prop_box_C", 0.f, 100.f, eid);
    if (!box || !RD::Cmd("tool prop_nail_C") || !RD::Cmd("carry " + std::to_string(eid))) return false;
    Before b;
    if (!Look(b)) return false;
    FVector at{}, extent{};
    TU::OnGT([&] { E::GetActorBounds(box, true, at, extent); });
    const std::string words = "forge 2 0 " + RD::Vec({at.X, at.Y, at.Z + extent.Z + 1.f}) + " -90 0 0";
    const bool passed = RD::Cmd(words) && JudgeRefused(b, BuildPlaceReason::Held, 1, facts);
    if (passed) RD::Cmd("ungrip");
    TU::OnGT([&] { E::DestroyActor(box); });
    return passed && !TU::Over();
}

bool LegPushed(std::string& facts) {
    uint32_t box = 0, nail = 0;
    void* const prop = Stand(L"/Game/objects/prop_box.prop_box_C", 0.f, 100.f, box);
    Before b;
    if (!prop || !RD::Cmd("tool prop_nail_C") || !Look(b)) return false;
    FVector at{}, extent{};
    TU::OnGT([&] { E::GetActorBounds(prop, true, at, extent); });
    const std::string words = TU::Text("pushnail %u 2 0 ", box) + RD::Vec({at.X, at.Y, at.Z + extent.Z + 1.f}) + " -90 0 0";
    if (!RD::Cmd(words) || !JudgeMade(b, "nail_C", nullptr, nail, facts) || !Clear(nail)) return false;
    TU::OnGT([&] { E::DestroyActor(prop); });
    return true;
}

bool Refused(const char* tool, const std::string& words, BuildPlaceReason why, std::string& facts) {
    Before b;
    std::string lines;
    if (!RD::Cmd(tool) || !RD::Cmd("lines", lines) || !Look(b) || !RD::Cmd(words) || !JudgeRefused(b, why, 0, facts)) return false;
    return RD::Cmd("oneline " + lines);
}

bool LegFar(std::string& facts) {
    return Refused("tool prop_nail_C", ForgeAt(coop::net::BuildPlaceVerb::HandNail, 3000.f), BuildPlaceReason::Reach, facts);
}
// A tool put away counts for ten seconds more, so the last leg's has to run out first.
bool LegNoTool(std::string& facts) {
    if (!RD::Cmd("tool prop_crowbar_C")) return false;
    const ULONGLONG until = ::GetTickCount64() + 11000;
    TU::Poll("the last tool forgotten", 15, [&] { return ::GetTickCount64() >= until; });
    return Refused("tool prop_crowbar_C", ForgeAt(coop::net::BuildPlaceVerb::HandNail, 100.f), BuildPlaceReason::Tool, facts);
}
bool LegJunk(std::string& facts) {
    Before b;
    if (!Look(b) || !RD::Cmd("forge 9 0 0 0 0 0 0 0")) return false;
    if (!TU::Poll("the junk ask counted", kDecideS, [&] { return BP::Read().refused > b.counts.refused; })) {
        TU::Fail("the host did not refuse an ask of no known verb");
        return false;
    }
    facts = "refused, unanswered";
    return true;
}

bool LegStart(std::string& facts) {
    bool on = false;
    TU::OnGT([&] { on = detail::CustomContentOn(); });
    if (!on) TU::Invalid("the host's Custom Content rule could not be set on");
    return on && RD::Cmd("custom") && RD::LegStart(facts);
}

struct Leg {
    const char* name;
    bool (*run)(std::string& facts);
};
const Leg kLegs[] = {{"wall", &LegWall},     {"dismantle", &LegDismantle}, {"fix", &LegFix},       {"nail", &LegNail},
                     {"pin", &LegPin},       {"gun", &LegGun},             {"hammer", &LegHammer}, {"switch", &LegSwitch},
                     {"held", &LegHeld},     {"pushed", &LegPushed},       {"far", &LegFar},       {"notool", &LegNoTool},
                     {"junk", &LegJunk}};

bool Run(const Leg& leg) {
    TU::StepIs(leg.name);
    std::string facts;
    const bool passed = leg.run(facts) && !TU::Over();
    if (passed) TU::StepPassed();
    else if (!TU::Over()) TU::Invalid("the leg ended with no word");
    UE_LOGI("build-place: leg %hs %hs", leg.name, passed ? ("ok " + facts).c_str() : TU::Said().c_str());
    return passed;
}

void RunHost() {
    namespace ST = coop::dev::drill_stage;
    if (!PS::Begin(TU::Tag())) return;
    TU::StepIs("start");
    if (!ST::HostUp() || !ST::GuestAlive()) return;
    if (!TU::Poll("the guest's join closed", 600, [] { return RD::GuestJoined(); })) {
        TU::Invalid("the guest's join never closed");
        return;
    }
    const std::vector<std::string> wanted =
        TU::Split(coop::config::ResolveString(::coop::config_registry::rows::build_place_drill_legs));
    for (const std::string& name : wanted)
        if (std::none_of(std::begin(kLegs), std::end(kLegs), [&](const Leg& l) { return name == l.name; }))
            return TU::Invalid("build_place_drill_legs names '%hs', which is no leg", name.c_str());
    if (!Run({"start", &LegStart})) return;
    for (const Leg& leg : kLegs)
        if ((wanted.empty() || std::find(wanted.begin(), wanted.end(), leg.name) != wanted.end()) && !Run(leg)) return;
    TU::PassAll();
}

bool Ready() { return coop::building_adopt::ReplaySettled() && coop::dev::drill_stage::GuestReady(); }
void NoRejoin() {}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    if (coop::config::ResolveEnum(::coop::config_registry::rows::build_place_drill) == "off") return 0;
    TU::Open(kTag, "buildp");
    if (harness::autotest::IsClientRole()) TU::RunGuest(&Ready, "leave", &NoRejoin, &detail::GuestRun);
    else RunHost();
    return 0;
}

}  // namespace coop::dev::build_place_drill
