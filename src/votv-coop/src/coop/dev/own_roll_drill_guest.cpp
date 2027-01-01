// coop/dev/own_roll_drill_guest.cpp -- the own-roll drill's guest: the host's commands, each run and answered. What a
// command judges it judges behind the host's marker; a bound says INVALID. See own_roll_drill_detail.h.

#include "own_roll_drill_detail.h"

#include "drill_creature_stage.h"  // the guest's guard (src-local)
#include "drill_turns.h"           // the marker and the game-thread tasks (src-local)
#include "drive_drill_verbs.h"     // the hand's throw (src-local)

#include "harness/autotest/meet.h"

#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_ground.h"  // ClearFloorAt
#include "coop/dev/drill_hand.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/set_clock.h"
#include "coop/element/class_load_wait.h"
#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/teleport_client.h"
#include "coop/world/greenfire_sync.h"
#include "coop/world/shared_births.h"  // the fires and the stones refused

#include "ue_wrap/actors/fire_extinguisher.h"
#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/greenfire.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace coop::dev::own_roll_drill::detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DR = coop::director;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace FX = ue_wrap::fire_extinguisher;
namespace GF = ue_wrap::greenfire;
namespace GS = coop::greenfire_sync::dev;
namespace HB = coop::hand_item;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

UE_FACT_FN(kRowAward, "own_roll_drill", L"lib_C", L"progressAchievement", Declared);
constexpr int kAwardTag = 0x4f524157;  // 'ORAW'

constexpr wchar_t kExtRow[] = L"fireExt";
constexpr wchar_t kExtClass[] = L"prop_fireExt_C";
constexpr float kEyeCm = 165.f;          // a standing player's eyes over the floor
constexpr float kFireAimUpCm = 80.f;     // the fire's place is at its foot

DR::InputStub g_firePress{L"InpActEvt_fire_K2Node_InputActionEvent_58"};
DR::InputStub g_fireRelease{L"InpActEvt_fire_K2Node_InputActionEvent_59"};

// The fire's ending as `armend` found this game.
ue_wrap::CachedObjRef g_copy, g_spawner;
size_t g_stones = 0;
uint32_t g_refusedStones = 0, g_ended = 0;
bool g_awarded = false, g_watchOn = false;

bool Mark(const std::string& word) {
    return TU::AwaitMark(DM::Tag::kOwnRoll, static_cast<uint32_t>(std::strtoul(word.c_str(), nullptr, 10)));
}
constexpr const char* kNoMark = "INVALID the host's marker never came";

void Face(const FVector& at) {
    void* const me = PL::Registry::Get().Local();
    if (void* const ctrl = me ? E::GetController(me) : nullptr)
        E::SetControlRotation(ctrl, DR::LookAt(E::GetCameraLocation(), at));
}

bool InHand(const wchar_t* cls) {
    return TU::Poll("the item in the guest's hand", 30,
                    [&] { return HB::LocalHandActor() != nullptr && HB::OwnAnnounced(cls); });
}

// Whether the fire spawner's own tick would bear nothing here: it is drawn on this screen, or it is not the fire's hour.
bool SpawnerHoldsBack(void* spawner) {
    bool drawn = false;
    if (E::TryWasRecentlyRendered(spawner, 0.2f, drawn) && drawn) return true;
    int hour = -1, minute = -1, day = -1;
    float sun = 0.f;
    return coop::dev::set_clock::ReadCurrent(hour, minute, day, sun) && (hour != 0 || day < kDay);
}

std::string Fire(uint32_t eid, const std::string& mark) {
    if (!Mark(mark)) return kNoMark;
    if (!TU::Poll("the fire's class", 30, [&] {
            return FireOf(eid) != nullptr || !coop::element::class_load_wait::IsParked("WorldActorSpawn", eid);
        }))
        return "INVALID the fire's class never loaded";
    int32_t left = -1;
    size_t count = 0;
    bool there = false, ticked = false, refused = false, held = false;
    TU::OnGT([&] {  // one look: the class load has ended, so the mirror is made or never will be
        void* const fire = FireOf(eid);
        there = fire != nullptr;
        if (!there) return;
        left = Left(fire);
        // The guest's own spawner is ticked once before the count, so that a fire of its own would be in it.
        void* const spawner = First(GF::kSpawnerClass);
        const uint32_t before = coop::shared_births::RefusalsOf(GF::kClass);
        ticked = CallVerb(spawner, L"ReceiveTick");
        refused = coop::shared_births::RefusalsOf(GF::kClass) > before;
        held = ticked && !refused && SpawnerHoldsBack(spawner);
        count = Live(GF::kClass).size();
    });
    if (!there) return "ok none";
    if (!ticked) return "INVALID the guest's green fire spawner could not be ticked";
    if (!refused && !held) return "FAIL the guest's green fire spawner was ticked for a fire and none was refused";
    UE_LOGI("[OWNROLL-DRILL] the guest's spawner was ticked: %hs",
            refused ? "its fire was refused" : "its own conditions held it back, so no refusal was tried");
    return TU::Text("ok %d %zu", left, count);
}

// Every key from the fourth word on is a live `cls` here, or not one, once what came behind the marker has settled.
std::string Keys(const std::vector<std::string>& words, bool present) {
    if (!Mark(words[1])) return kNoMark;
    const std::wstring cls = Wide(words[2]);
    std::string wrong;
    const bool right = TU::Poll("the host's things", 10, [&] {
        wrong.clear();
        for (size_t i = 3; i < words.size(); ++i)
            if ((ByKey(cls.c_str(), Wide(words[i])) != nullptr) != present) wrong = words[i];
        return wrong.empty();
    });
    if (right) return "ok";
    return "INVALID the guest " + std::string(present ? "does not have the " : "still has the ") + words[2] + " of key " +
           wrong + " behind the host's marker";
}

std::string Plant(const std::vector<std::string>& words) {
    if (!Mark(words[1])) return kNoMark;
    const bool there = TU::Poll("the host's plant", 10, [&] {
        std::vector<void*> plants;
        ue_wrap::growing_plant::List(plants);
        for (void* p : plants)
            if (ue_wrap::growing_plant::Key(p) == Wide(words[2])) return true;
        return false;
    });
    return there ? "ok" : "INVALID the guest does not have the host's new sugarcane behind the host's marker";
}

std::string Mound(const std::vector<std::string>& words) {
    if (!Mark(words[1])) return kNoMark;
    const FVector want{std::strtof(words[2].c_str(), nullptr), std::strtof(words[3].c_str(), nullptr),
                       std::strtof(words[4].c_str(), nullptr)};
    const bool there = TU::Poll("the host's mound", 10, [&] {
        for (void* m : Live(L"dirthole_item_C")) {
            FVector at{};
            if (E::TryGetActorLocation(m, at) && Distance(at, want) <= 1.f) return true;
        }
        return false;
    });
    return there ? "ok"
                 : "INVALID the guest does not have the altar's mound at the host's place behind the host's marker";
}

// The guest at `floor`, a spot its caller measured to hold a player: on foot, or, where no walk gets there, by the
// game's own teleport, and the log says which.
bool GoTo(const FVector& floor, float reachCm, const char* what, bool keepHand = false) {
    if (harness::autotest::meet::WalkToPoint(TU::Tag(), floor, reachCm, what, keepHand)) return true;
    TU::OnGT([&] { coop::teleport_client::ApplyLocally({floor.X, floor.Y, floor.Z + 100.f, 0.f, 0.f, 0.f}); });
    const bool there = TU::Poll("the guest put at its stand", 10, [&] {
        void* const me = PL::Registry::Get().Local();
        FVector at{};
        return me && E::TryGetActorLocation(me, at) && std::hypot(at.X - floor.X, at.Y - floor.Y) <= reachCm;
    });
    UE_LOGI("[OWNROLL-DRILL] no walk reached %hs: the guest was %hs there by the game's teleport", what,
            there ? "put" : "NOT put");
    return there;
}

// The guest's own air box at the host's spot, and a rock thrown into it from beside it by the game's own throw.
std::string Rune(const std::vector<std::string>& words) {
    const FVector floor{std::strtof(words[1].c_str(), nullptr), std::strtof(words[2].c_str(), nullptr),
                        std::strtof(words[3].c_str(), nullptr)};
    const FVector box{floor.X, floor.Y, floor.Z + kRuneBoxUpCm};
    FVector stand{};
    bool stood = false;
    TU::OnGT([&] {
        FVector base{};
        if (!BaseSpot(base) || !StandRuneBox(floor)) return;
        const float x = base.X - floor.X, y = base.Y - floor.Y, len = std::hypot(x, y);  // on the side the guest comes from
        stand = {floor.X + x / len * kRuneStandCm, floor.Y + y / len * kRuneStandCm, floor.Z};
        stood = true;
    });
    if (!stood) return "INVALID the guest could not stand an air box";
    if (!GoTo(stand, 60.f, "the stand beside the air box")) return "INVALID the guest never stood beside the air box";
    bool took = false;
    TU::OnGT([&] { took = coop::dev::drill_hand::TakeIntoHandNow(L"rock", L"prop_C", nullptr, kRockKey); });
    if (!took || !InHand(L"prop_C")) return "INVALID the guest's hand never held the rock";
    TU::OnGT([&] { Face(box); });
    if (!DS::Frames(5)) return "INVALID no frames were counted";
    bool threw = false;
    TU::OnGT([&] {
        Face(box);
        threw = coop::dev::drive_drill_verbs::Throw(PL::Registry::Get().Local());
    });
    return threw ? "ok" : "INVALID throwHoldingProp did not run";
}

// The guest walks back and forth at the base until the host's next marker, so its puppet has a walker's speed.
std::string Walk() {
    FVector home{}, away{};
    bool spots = false;
    uint32_t marks = 0;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        if (!me || !BaseSpot(home)) return;
        for (int i = 0; i < 8 && !spots; ++i) {
            const float a = static_cast<float>(i) * 0.785398f;
            const FVector want{home.X + 1200.f * std::cos(a), home.Y + 1200.f * std::sin(a), home.Z};
            spots = E::ProjectToNav(me, want, {300.f, 300.f, 300.f}, &away) && DR::RouteInLegs(me, home, away, 150.f);
        }
        marks = DM::Count(DM::Tag::kOwnRoll);
    });
    if (!spots) return "INVALID no second spot to walk to at the base";
    const auto start = [&](bool out) {
        std::shared_ptr<DR::BackgroundWalk> walk;
        TU::OnGT([&] { walk = DR::StartBackgroundWalk(out ? away : home, 150.f, 30, false, nullptr, false, true); });
        return walk;
    };
    bool out = true, told = false;
    std::shared_ptr<DR::BackgroundWalk> walk = start(out);
    for (int i = 0; i < 4000 && !told && walk; ++i) {
        TU::OnGT([&] { told = DM::Count(DM::Tag::kOwnRoll) > marks; });
        if (!told && walk->state.load() != 0) {
            out = !out;
            walk = start(out);
        }
        ::Sleep(100);
    }
    if (!walk) return "INVALID the walk did not start";
    DR::CancelBackgroundWalk(*walk);
    TU::Poll("the walk to end", 10, [&] { return walk->state.load() != 0; });
    return told ? "ok" : "INVALID the host's word to stop walking never came";
}

std::string PropAt(const std::vector<std::string>& words) {
    if (!Mark(words[1])) return kNoMark;
    const auto eid = static_cast<EL::ElementId>(std::strtoul(words[2].c_str(), nullptr, 10));
    FVector at{};
    bool there = false;
    TU::OnGT([&] {
        void* const prop = EL::LiveActorOfType(eid, EL::ElementType::Prop);
        there = prop && E::TryGetActorLocation(prop, at);
    });
    return there ? TU::Text("ok %.1f %.1f %.1f", at.X, at.Y, at.Z) : std::string("ok none");
}

// A floor near the fire that holds a player whose eyes see it, inside the spray's 750 cm ray. Game thread.
bool SprayStand(void* fire, const FVector& at, FVector& stand) {
    void* const me = PL::Registry::Get().Local();
    const FVector aim{at.X, at.Y, at.Z + kFireAimUpCm};
    for (const float cm : {450.f, 600.f}) {
        for (int i = 0; me && i < 16; ++i) {
            const float a = static_cast<float>(i) * 0.392699f;
            FVector floor{};
            if (!coop::dev::drill_ground::ClearFloorAt(
                    me, {at.X + cm * std::cos(a), at.Y + cm * std::sin(a), at.Z + 50.f}, 30.f, "OWNROLL-DRILL", floor))
                continue;
            ue_wrap::trace::Hit hit;
            if (!ue_wrap::trace::LineHitStatDyn(me, {floor.X, floor.Y, floor.Z + kEyeCm}, aim, &hit)) continue;
            if (hit.blocked && hit.actor != fire) continue;
            stand = floor;
            return true;
        }
    }
    return false;
}

// The guest's spray. The fire's pull at a player's eyes is the game's own and is not fought: it turns the view to the fire
// and carries the walker nearer, both of which the spray wants, and the guest is put back at the base right after it.
std::string Spray(uint32_t eid) {
    FVector at{}, stand{};
    bool found = false, clear = false, guarded = false, took = false;
    TU::OnGT([&] {
        void* const fire = FireOf(eid);
        found = fire && E::TryGetActorLocation(fire, at);
        clear = found && SprayStand(fire, at, stand);
        at.Z += kFireAimUpCm;
        guarded = DS::GuardSelf(true);
        TU::Heal();
        FX::ResolveNames();
        took = coop::dev::drill_hand::TakeIntoHandNow(kExtRow, kExtClass);
    });
    if (!found) return "INVALID the guest has no copy of the fire to spray";
    if (!clear) return "INVALID no clear floor near the fire sees it";
    if (!guarded) return "INVALID the guest could not be held safe for the spray";
    if (!took || !InHand(kExtClass)) return "INVALID the guest's hand never held an extinguisher";
    if (!GoTo(stand, 150.f, "the stand before the green fire", /*keepHand=*/true))
        return "INVALID the guest never reached the fire";
    uint32_t marks = 0;
    bool pressed = false;
    TU::OnGT([&] { Face(at); });
    if (!DS::Frames(30)) return "INVALID no frames were counted";  // the host's puppet takes the aim first
    TU::OnGT([&] {
        marks = DM::Count(DM::Tag::kOwnRoll);
        void* const hand = HB::LocalHandActor();
        if (!FX::IsExtinguisher(hand)) return;
        FX::WriteCharge(hand, 1.f);  // a take leaves it empty
        Face(at);
        pressed = DR::PressInputEvent(PL::Registry::Get().Local(), g_firePress);
    });
    if (!pressed) return "INVALID the press through the input stub did not run";
    bool fired = false, fell = false, lost = false, spent = false;
    for (int i = 0; i < 1200 && !fell && !lost && !spent; ++i) {
        TU::OnGT([&] {
            void* const hand = HB::LocalHandActor();
            bool firing = false;
            lost = !FX::ReadSpraying(hand, firing);
            fired = fired || firing;
            spent = fired && !firing;
            Face(at);
            fell = DM::Count(DM::Tag::kOwnRoll) > marks;
        });
        ::Sleep(100);
    }
    TU::OnGT([] { DR::PressInputEvent(PL::Registry::Get().Local(), g_fireRelease); });
    const bool ended = TU::Poll("the guest's spray to end", 10, [] {
        bool firing = false;
        return FX::ReadSpraying(HB::LocalHandActor(), firing) && !firing;
    });
    bool moved = false;
    uint32_t refused = 0;
    TU::OnGT([&] {
        moved = ToBase();  // out of the fire's pull
        TU::Heal();
        DS::GuardSelf(false);
        refused = GS::RefusedTouches();
    });
    if (!fired) return "INVALID the press never started the guest's spray";
    if (!fell) return "INVALID the guest's spray ended before the host's word that the count fell";
    if (!ended) return "INVALID the released spray did not read as ended";
    if (!moved) return "INVALID the guest was not put back at the base";
    return TU::Text("ok %u", refused);
}

// The award the fire's ending calls is seen and cancelled, so nothing is unlocked on a test profile; every other
// achievement runs.
sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset s_achievement(L"achievement");
    const int32_t off = c.function && c.locals ? s_achievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), L"greenfiregone"))
        return sg::Verdict::Run;
    g_awarded = true;
    return sg::Verdict::Cancel;
}

std::string ArmEnd(uint32_t eid) {
    bool there = false;
    TU::OnGT([&] {
        void* const fire = FireOf(eid);
        void* const spawner = First(GF::kSpawnerClass);
        there = fire && spawner;
        g_copy.Set(fire);
        g_spawner.Set(spawner);
        g_stones = Live(kStoneClass).size();
        g_refusedStones = coop::shared_births::RefusalsOf(kStoneClass);
        g_ended = GS::EndedByItself();
        g_awarded = false;
        if (!g_watchOn && sg::IsInstalled()) g_watchOn = sg::WatchName(kRowAward, kAwardTag, &OnAward, nullptr);
    });
    if (!there) return "INVALID the guest has no copy of the fire, or no green fire spawner";
    return g_watchOn ? "ok" : "INVALID the award's watch was refused";
}

std::string Ended(const std::string& mark) {
    if (!Mark(mark)) return kNoMark;
    bool behind = false;
    TU::OnGT([&] { behind = g_copy.Is(g_copy.Raw()); });
    if (!behind) return "FAIL the guest's copy went at the host's destroy, not by its own ending";
    if (!TU::Poll("the copy's own ending", 60, [] { return !g_copy.Is(g_copy.Raw()); }))
        return "INVALID the guest's copy never ended";
    if (!TU::Poll("the fire module's word of that end", 10, [] { return GS::EndedByItself() > g_ended; }))
        return "INVALID the fire module never said the copy had ended by its own ending";
    bool awarded = false, watching = false, spawner = false;
    uint32_t refused = 0;
    size_t stones = 0;
    TU::OnGT([&] {
        awarded = g_awarded;
        watching = sg::NameWatchLive(kRowAward, kAwardTag);
        refused = coop::shared_births::RefusalsOf(kStoneClass) - g_refusedStones;
        stones = Live(kStoneClass).size();
        spawner = g_spawner.Is(g_spawner.Raw());
    });
    if (!awarded && !watching) return "INVALID the award's watch is not live";
    if (!awarded) return "FAIL the achievement's call was not made on the guest";
    if (refused != 1) return TU::Text("FAIL the guest refused %u stone(s) where the ending bears one", refused);
    if (stones > g_stones) return "FAIL the guest has a stone of its own from the ending";
    if (spawner) return "FAIL the guest's green fire spawner stands after the ending";
    return "ok";
}

}  // namespace

std::string RunCommand(int /*n*/, const std::string& command) {
    const std::vector<std::string> w = Words(command);
    const std::string verb = w.empty() ? std::string() : w[0];
    const auto number = [&](size_t i) { return static_cast<uint32_t>(std::strtoul(w[i].c_str(), nullptr, 10)); };
    if (verb == "fire" && w.size() == 3) return Fire(number(1), w[2]);
    if (verb == "rows") return CheckRows();
    if (verb == "has" && w.size() >= 4) return Keys(w, true);
    if (verb == "gone" && w.size() >= 4) return Keys(w, false);
    if (verb == "plant" && w.size() == 3) return Plant(w);
    if (verb == "mound" && w.size() == 5) return Mound(w);
    if (verb == "rune" && w.size() == 4) return Rune(w);
    if (verb == "tobase") {
        FVector base{};
        bool spot = false;
        TU::OnGT([&] { spot = BaseSpot(base); });
        if (spot && harness::autotest::meet::WalkToPoint(TU::Tag(), base, 200.f, "the base")) return "ok";
        TU::OnGT([&] { spot = ToBase(); });
        return spot && TU::Poll("the guest put at the base", 10,
                                [&] {
                                    FVector at{};
                                    return E::TryGetActorLocation(PL::Registry::Get().Local(), at) &&
                                           Distance(at, base) <= 300.f;
                                })
                   ? "ok"
                   : "INVALID the guest never reached the base";
    }
    if (verb == "walk") return Walk();
    if (verb == "propat" && w.size() == 3) return PropAt(w);
    if (verb == "spray" && w.size() == 2) return Spray(number(1));
    if (verb == "read" && w.size() == 3) {
        if (!Mark(w[2])) return kNoMark;
        int32_t left = -1;
        TU::OnGT([&] { left = Left(FireOf(number(1))); });
        return TU::Text("ok %d", left);
    }
    if (verb == "armend" && w.size() == 2) return ArmEnd(number(1));
    if (verb == "ended" && w.size() == 2) return Ended(w[1]);
    return "INVALID unknown command";
}

}  // namespace coop::dev::own_roll_drill::detail
