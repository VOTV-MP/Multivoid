// coop/dev/shared_things_drill.cpp -- see coop/dev/shared_things_drill.h.

#include "coop/dev/shared_things_drill.h"

#include "shared_things_acts.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/props/tool_touch.h"
#include "coop/world/level_things.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <sstream>
#include <string>

namespace coop::dev::shared_things_drill {
namespace {

namespace AC = coop::dev::shared_things_acts;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace LT = coop::level_things;
namespace PF = coop::prop_act_families;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "things";
constexpr const char* kHead    = "[THINGS-DRILL] ";
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID
constexpr uint64_t kActMs      = 3000;     // between the guest's acts
constexpr int      kReads      = 30;       // the guest's reads, one a second, for both worlds to meet

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::shared_things_drill) == "run";
    return on;
}

// The props the host stands, in the order of the ids it names.
enum Thing : int { kCats, kPlush, kDetector, kStick, kHoney, kBottle, kBunk, kNest, kGray, kFus, kGeiger, kButton, kSwitch,
                   kMeal, kDough, kIngot, kArcade, kThings };
struct Stand {
    const char* name;
    const wchar_t* path;
    float cm;        // from the guest
};
constexpr Stand kStands[kThings] = {
    {"cats", L"/Game/objects/prop_3cats.prop_3cats_C", 120.f},
    {"plush", L"/Game/objects/prop_abplush.prop_abplush_C", 120.f},
    {"detector", L"/Game/objects/prop_gdetec.prop_gdetec_C", 120.f},
    {"stick", L"/Game/objects/prop_glowstick_col.prop_glowstick_col_C", 120.f},
    {"honey", L"/Game/objects/prop_jar_honey.prop_jar_honey_C", 120.f},
    {"bottle", L"/Game/objects/prop_emptyBottle.prop_emptyBottle_C", 120.f},
    {"bunk", L"/Game/objects/prop_bunkbedSleepable.prop_bunkbedSleepable_C", 250.f},
    {"nest", L"/Game/objects/prop_cockroachNest.prop_cockroachNest_C", 180.f},
    {"gray", L"/Game/objects/prop_grayFigure.prop_grayFigure_C", 180.f},
    {"thiccfus", L"/Game/objects/prop_thiccfus.prop_thiccfus_C", 180.f},
    {"geiger", L"/Game/objects/prop_radDetec.prop_radDetec_C", 180.f},
    {"button", L"/Game/objects/prop_wireComponent_button.prop_wireComponent_button_C", 180.f},
    {"switch", L"/Game/objects/prop_wireComponent_switch.prop_wireComponent_switch_C", 180.f},
    {"meal", L"/Game/objects/prop_cookingFood_shrimp1.prop_cookingFood_shrimp1_C", 180.f},
    {"dough", L"/Game/objects/prop_doughball.prop_doughball_C", 120.f},
    {"ingot", L"/Game/objects/prop_goldenIngot.prop_goldenIngot_C", 180.f},
    {"arcade", L"/Game/objects/prop_arcade.prop_arcade_C", 400.f},
};
// What the stand and the acts make, counted before and after on both peers: the stacker's copy
// stands beside a stood one, and the gift stands alone: the heat burns the stood meal up.
struct Made {
    const wchar_t* cls;
    const char* many;
    const wchar_t* row = nullptr;   // a class many rows share: this row's alone
};
constexpr Made kMade[] = {{L"prop_gasBottle_C", "1"}, {L"bed_bunkMattress_C", "1"}, {L"prop_C", "1", L"cleanJar"},
                          {L"prop_thiccfus_C", "2"}, {L"prop_cookingFood_shrimp1_C", "1"}};

enum class Step : uint8_t { Arm, Enrol, Await, Act, Report, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_eids[kThings] = {};
int g_madeBefore[std::size(kMade)] = {};
int g_act = 0;
bool g_armed = false;      // the act's item was taken into the hand
int g_reads = 0;
ue_wrap::CachedObjRef g_props[kThings];   // HOST
ue_wrap::CachedObjRef g_dish;             // HOST: its tick is stopped for the run

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
uint64_t Since() { return ::GetTickCount64() - g_stepMs; }
void* Me() { return coop::players::Registry::Get().Local(); }

int LiveExact(const wchar_t* cls, const wchar_t* row = nullptr) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::IsDefaultObject(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), cls) &&
            (!row || _wcsicmp(ue_wrap::prop::GetPropNameString(o).c_str(), row) == 0)) ++n;
    return n;
}
void CountBefore() {
    for (size_t i = 0; i < std::size(kMade); ++i) g_madeBefore[i] = LiveExact(kMade[i].cls, kMade[i].row);
}

// A prop's shared state as its family reads it: the bytes in hex, "gone" for an ended prop.
std::string StateOf(uint32_t eid) {
    void* const prop = EL::LivePropActor(eid);
    if (!prop) return "gone";
    const PF::Family* const f = PF::StateFamilyOf(prop);
    uint8_t buf[PF::kMaxStateBytes] = {};
    uint8_t len = 0;
    if (!f || !f->read(prop, buf, len)) return "none";
    std::string out;
    char two[3];
    for (uint8_t i = 0; i < len; ++i) {
        std::snprintf(two, sizeof two, "%02x", buf[i]);
        out += two;
    }
    return out;
}

// This world as one line: the level things' digests, what the acts made, then each prop's state.
std::string World() {
    std::string out;
    for (int k = 0; k < static_cast<int>(LT::Kind::Count); ++k) {
        const LT::dev::Look l = LT::dev::Read(static_cast<LT::Kind>(k));
        char one[48];
        std::snprintf(one, sizeof one, "%d/%d/%08x ", l.on, l.count, l.digest);
        out += one;
    }
    for (size_t i = 0; i < std::size(kMade); ++i) out += std::to_string(LiveExact(kMade[i].cls, kMade[i].row) - g_madeBefore[i]) + " ";
    for (int i = 0; i < kThings; ++i) out += StateOf(g_eids[i]) + " ";
    return out + std::to_string(coop::tool_touch::Standing()) + " " + AC::Words();
}

std::string WordAt(const std::string& line, int index) {
    std::istringstream in(line);
    std::string w;
    for (int i = 0; i <= index; ++i)
        if (!(in >> w)) return {};
    return w;
}

// A world in the chat's room: its line, hashed. Both peers log the line whole.
std::string Hash(const std::string& line) {
    uint32_t h = 2166136261u;
    for (const char c : line) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    char out[12];
    std::snprintf(out, sizeof out, "%08x", h);
    return out;
}

// What an act left behind in the world `w` and is not there.
std::string Missing(const std::string& w, bool guest) {
    const int made = static_cast<int>(LT::Kind::Count), state = made + static_cast<int>(std::size(kMade));
    std::string out;
    for (size_t i = 0; i < std::size(kMade); ++i)
        if (WordAt(w, made + static_cast<int>(i)) != kMade[i].many) out += " made" + std::to_string(i);
    if (WordAt(w, state + kThings) != "1") out += " chrome";
    const auto st = [&](Thing t) { return WordAt(w, state + t); };
    // A critter's bytes begin with its kind and its count; a switch's with on; a colour's are three floats.
    for (const Thing t : {kCats, kPlush, kFus, kGeiger, kButton})
        if (st(t).size() < 4 || st(t).substr(2, 2) == "00") out += std::string(" ") + kStands[t].name;
    if (st(kDetector).substr(0, 2) != "01") out += " detector";
    if (st(kSwitch).substr(0, 2) != "00") out += " switch";   // born on
    if (st(kStick).size() != 24 || st(kStick) == std::string(24, '0')) out += " stick";
    if (st(kHoney) != "gone") out += " honey";
    if (st(kBottle) != "gone") out += " bottle";
    if (st(kDough) != "gone") out += " dough";
    if (st(kGray).size() != 24) out += " gray";
    return out + AC::Missing(guest);
}

// ---- the host ----

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    AC::GrantSandbox(false);
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// Slot 1's body, which stands here a few seconds after its world is ready.
bool GuestStands() {
    const coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose();
}

bool StandAll(std::string& why) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    FVector by{};
    if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), by)) {
        why = "slot 1 has no body here";
        return false;
    }
    for (int i = 0; i < kThings; ++i) {
        const float turn = 6.2831853f * static_cast<float>(i) / static_cast<float>(kThings);
        void* const cls = ue_wrap::asset_load::LoadObjectByPath(kStands[i].path);
        void* const prop = cls ? E::SpawnActor(cls, FVector{by.X + kStands[i].cm * std::cos(turn), by.Y + kStands[i].cm * std::sin(turn),
                                                            by.Z + 20.f})
                               : nullptr;
        if (!prop) {
            why = std::string("the host could not stand the ") + kStands[i].name;
            return false;
        }
        g_props[i].Set(prop);
    }
    // The nest's roaches would eat the meal before the guest's turn at it: their master stands still for the run.
    for (void* o : R::FindObjectsByClass(L"cockroachMaster_C"))
        if (o && R::IsLive(o) && !R::IsDefaultObject(o)) E::SetActorTickEnabled(o, false);
    return true;
}

// The level things moved by their own bodies. The dish's tick would close its base again at once, so it is stopped for the run.
bool MoveLevel(std::string& why) {
    for (int k = 0; k < static_cast<int>(LT::Kind::Count); ++k) {
        const auto kind = static_cast<LT::Kind>(k);
        void* const thing = LT::dev::First(kind);
        const LT::dev::Look l = LT::dev::Read(kind);
        // A world without one: its digests are both empty. The candle is the guest's to light, the record its to make.
        if (!thing || kind == LT::Kind::Candle || kind == LT::Kind::Arcade) continue;
        if (kind != LT::Kind::Lamp) E::SetActorTickEnabled(thing, false);
        if (kind == LT::Kind::Dish) g_dish.Set(thing);
        if (LT::dev::Put(kind, thing, kind == LT::Kind::Warp ? 0x1FFu : kind == LT::Kind::Rack ? AC::kBottles : l.on == 0 ? 1u : 0u)) continue;
        why = "the host could not change level thing " + std::to_string(k);
        return false;
    }
    LT::dev::MoveGraffiti();
    return true;
}

void HostTick(coop::net::Session* s) {
    std::string why, rest;
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready") ||
            !GuestStands()) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        CountBefore();
        if (!StandAll(why) || !MoveLevel(why)) return HostEnds(RV::Outcome::Invalid, why);
        Next(Step::Enrol);
        return;
    case Step::Enrol: {
        std::string ids;
        for (int i = 0; i < kThings; ++i) {
            void* const prop = g_props[i].Get();
            const EL::ElementId eid = prop ? EL::Registry::Get().EidForActor(prop) : EL::kInvalidId;
            if (eid == EL::kInvalidId) {
                if (Since() > 30000) HostEnds(RV::Outcome::Invalid, std::string("no element id for the ") + kStands[i].name);
                return;
            }
            g_eids[i] = static_cast<uint32_t>(eid);
            ids += std::to_string(g_eids[i]) + " ";
        }
        DC::Say(std::string(kHead) + "host go " + ids);
        // One roll of the geiger counter that cannot miss: a source on it, of full strength.
        void* const geiger = g_props[kGeiger].Get();
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(geiger), L"detected"));
        FVector at{};
        if (!E::TryGetActorLocation(geiger, at) || !f.valid() || !f.Set<FVector>(L"loc", at) || !f.Set<float>(L"dist", 1000.f) ||
            !f.Set<float>(L"pow", 1.f) || !ue_wrap::Call(geiger, f))
            return HostEnds(RV::Outcome::Invalid, "the geiger counter's roll did not run");
        AC::GrantSandbox(true);
        if (!LT::dev::ShowBones()) return HostEnds(RV::Outcome::Invalid, "the bones' skeleton was not shown");
        if (!AC::Scare()) return HostEnds(RV::Outcome::Invalid, "the host's mannequin was not set down");
        Next(Step::Await);
        return;
    }
    case Step::Await: {
        if (DC::SeenRestOf(std::string(kHead) + "c1 stuck ", &rest)) return HostEnds(RV::Outcome::Invalid, "slot 1: " + rest);
        for (int n = g_reads + 1; n <= kReads; ++n) {
            if (!DC::SeenRestOf(std::string(kHead) + "c1 read " + std::to_string(n) + ": ", &rest)) break;
            g_reads = n;
            const std::string mine = World();
            const std::string missing = Missing(mine, false);
            const bool same = WordAt(rest, 0) == Hash(mine);
            if (same && missing.empty() && WordAt(rest, 1).empty()) return HostEnds(RV::Outcome::Pass, "both worlds: " + Hash(mine));
            UE_LOGI("%shost: read %d: the guest's %s; the host's %s %s (missing:%s), %u level uses served", kHead, n, rest.c_str(),
                    Hash(mine).c_str(), mine.c_str(), missing.c_str(), LT::dev::AsksServed());
            if (n == kReads)
                return HostEnds(RV::Outcome::Fail, std::string(same ? "the worlds agree" : "the worlds differ") + ", missing:" +
                                                       (missing.empty() ? " nothing" : missing) + "; the guest's hash and its missing: " + rest);
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the guest never reported");
        return;
    }
    default: return;
    }
}

// ---- the guest ----

bool TakeInHand(const wchar_t* row, const wchar_t* path, const wchar_t* cls) {
    return ue_wrap::asset_load::LoadObjectByPath(path) && coop::dev::drill_hand::TakeIntoHandNow(row, cls);
}
void* Held() {
    E::MainPlayerGrabState g{};
    return E::ReadMainPlayerGrabState(Me(), g) ? g.holdingActor : nullptr;
}
bool Action(void* prop, uint8_t action) {
    FVector at{};
    E::TryGetActorLocation(prop, at);
    return ue_wrap::prop_use::CallActionOptionIndex(prop, Me(), nullptr, at, action, nullptr);
}

bool Squeak(void* plush) {
    int32_t off = -1;
    uint8_t mask = 0;
    void* const me = Me();
    if (!me || !R::FindBoolProperty(R::ClassOf(me), L"input_alt", off, mask) || off < 0) return false;
    uint8_t& b = static_cast<uint8_t*>(me)[off];
    const uint8_t was = b;
    b = static_cast<uint8_t>(b | mask);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(plush), L"player_use"));
    const bool ran = f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(plush, f);
    b = was;
    return ran;
}

bool Paint(void* stick) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(stick), L"intComs_applyColor"));
    return f.valid() && f.Set<ue_wrap::FLinearColor>(L"color", ue_wrap::FLinearColor{1.f, 0.25f, 0.f, 1.f}) && ue_wrap::Call(stick, f);
}

bool Pour(void* bottle) {
    void* const can = Held();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(bottle), L"gascanFuel"));
    return can && f.valid() && f.Set<void*>(L"gascan", can) && f.Set<void*>(L"player", Me()) && ue_wrap::Call(bottle, f);
}

bool LayMattress(void* bed) {
    void* const bag = Held();
    const int32_t off = R::FindPropertyOffset(R::ClassOf(bed), L"mattressBottom");
    void* const level = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(bed) + off) : nullptr;
    FVector at{};
    E::TryGetActorLocation(bed, at);
    return bag && level &&
           ue_wrap::prop_use::CallPlayerUsedOn(bed, Me(), nullptr, at, level, bag, ue_wrap::fname_utils::StringToFName(L"sleepingbag_m"));
}

struct Act {
    Thing thing;
    bool (*arm)();        // the held item it needs, a step ahead
    bool (*run)(void* prop);
};
const Act kActs[] = {
    {kCats, nullptr, [](void* p) { return Action(p, 4); }},
    {kPlush, nullptr, &Squeak},
    {kDetector, nullptr, [](void* p) { return Action(p, 4); }},
    {kStick, nullptr, &Paint},
    {kNest, nullptr, [](void* p) { return Action(p, 4); }},
    {kFus, nullptr, [](void* p) { return Action(p, 4); }},
    {kSwitch, nullptr, [](void* p) { return Action(p, 5); }},
    {kButton, nullptr, [](void* p) { return Action(p, 4); }},
    {kHoney, nullptr, [](void* p) { return Action(p, 4); }},
    {kBottle, [] {
        const float full = 100.f;   // an empty can pours nothing
        return ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_gascan.prop_gascan_C") &&
               coop::dev::drill_hand::TakeIntoHandNow(L"gascan", L"prop_gascan_C", &full); }, &Pour},
    {kBunk, [] { return TakeInHand(L"sleepingbag_m", L"/Game/objects/prop_sleepingbag_mattress.prop_sleepingbag_mattress_C",
                                   L"prop_sleepingbag_mattress_C"); }, &LayMattress},
    {kArcade, nullptr, [](void*) { return AC::PlayArcade(); }},
    {kDough, [] { return coop::dev::drill_hand::TakeIntoHandNow(L"rollingpin", L"prop_C"); }, &AC::Roll},
    // The sandbox's tools, by the toolgun in the hand.
    {kCats, [] { return TakeInHand(L"toolgun", L"/Game/objects/prop_toolgun.prop_toolgun_C", L"prop_toolgun_C"); },
     [](void* p) { return AC::Press(Held(), L"chromium", p); }},
    {kMeal, nullptr, [](void* p) { return AC::Press(Held(), L"foodTemp", p); }},
    {kFus, nullptr, [](void* p) { return AC::Press(Held(), L"stacker", p); }},
    // The guest's own gift and scare, then the level's things, each beside it.
    {kCats, nullptr, [](void*) { return AC::Gift(); }},
    {kCats, nullptr, [](void*) { AC::Scare(); return true; }},
    {kCats, [] { return TakeInHand(L"lighter", L"/Game/objects/prop_lighter.prop_lighter_C", L"prop_lighter_C") && AC::GoTo(LT::Kind::Candle); },
     [](void*) { return AC::Use(LT::Kind::Candle); }},
    {kCats, [] { return AC::GoTo(LT::Kind::Rack); }, [](void*) { return AC::Use(LT::Kind::Rack); }},
    {kCats, [] { return AC::GoTo(LT::Kind::Warp); }, [](void*) { return AC::Use(LT::Kind::Warp); }},
    {kCats, nullptr, [](void*) { return AC::GoHome(); }},
};

// A guest that is full takes no honey: its hunger is set down first.
void GoHungry() {
    int32_t off = -1;
    void* const save = ue_wrap::economy::SaveSlotPtr();
    if (save) off = R::FindPropertyOffset(R::ClassOf(save), L"food");
    const float some = 40.f;
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(save) + off, &some, sizeof(some));
}

void Stuck(const std::string& why) {
    UE_LOGW("%sclient: %s", kHead, why.c_str());
    DC::Say(std::string(kHead) + "c1 stuck " + why);
    Next(Step::Done);
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    std::string rest;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady() || !Me()) return;
        CountBefore();
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Enrol);
        return;
    case Step::Enrol: {
        if (!DC::SeenRestOf(std::string(kHead) + "host go ", &rest)) return;
        std::istringstream in(rest);
        for (uint32_t& e : g_eids)
            if (!(in >> e)) return Stuck("the host's ids did not read");
        for (int i = 0; i < kThings; ++i)
            if (!EL::LivePropActor(g_eids[i])) {
                if (Since() > 60000) Stuck(std::string("the ") + kStands[i].name + " never reached the guest");
                return;
            }
        GoHungry();
        g_act = 0;
        Next(Step::Act);
        return;
    }
    case Step::Act: {
        if (Since() < kActMs) return;
        if (g_act >= static_cast<int>(std::size(kActs))) return Next(Step::Report);
        const Act& a = kActs[g_act];
        if (a.arm && !g_armed) {
            if (!a.arm()) return Stuck(std::string("no item in the hand for the ") + kStands[a.thing].name);
            g_armed = true;
            return Next(Step::Act);
        }
        void* const prop = EL::LivePropActor(g_eids[a.thing]);
        const bool ran = prop && a.run(prop);
        UE_LOGI("%sclient: the %s used (ran=%d)", kHead, kStands[a.thing].name, ran ? 1 : 0);
        if (!ran) return Stuck(std::string("the use of the ") + kStands[a.thing].name + " did not run");
        g_armed = false;
        ++g_act;
        return Next(Step::Act);
    }
    case Step::Report: {
        if (Since() < 1000 || g_reads >= kReads) return;
        const std::string w = World();
        ++g_reads;
        UE_LOGI("%sclient: read %d: %s refused=%llu stirs=%u walker=%u", kHead, g_reads, w.c_str(),
                static_cast<unsigned long long>(LT::dev::Refused()), LT::dev::StirsPlayed(), LT::dev::WalkerPlaces());
        DC::Say(std::string(kHead) + "c1 read " + std::to_string(g_reads) + ": " + Hash(w) + Missing(w, true));
        return Next(Step::Report);
    }
    default: return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    AC::WatchHeat(EL::LivePropActor(g_eids[kMeal]), s->role() == coop::net::Role::Host);
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (void* const dish = g_dish.Get()) E::SetActorTickEnabled(dish, true);
    g_dish.Reset();
    for (ue_wrap::CachedObjRef& p : g_props) p.Reset();
    g_armed = false;
    g_act = g_reads = 0;
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
}

}  // namespace coop::dev::shared_things_drill
