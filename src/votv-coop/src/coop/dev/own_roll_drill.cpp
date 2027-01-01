// coop/dev/own_roll_drill.cpp -- see coop/dev/own_roll_drill.h. The host's half: it leads the steps and says the verdict;
// the guest's half is own_roll_drill_guest.cpp.

#include "coop/dev/own_roll_drill.h"

#include "drill_creature_stage.h"  // the players stood ready, PlaceAhead (src-local)
#include "drill_turns.h"           // the turns, the marker and the verdict (src-local)
#include "own_roll_drill_detail.h"

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns: the element, in the birth's own task
#include "coop/dev/drill_ground.h"          // Quiet: a prop that lies still
#include "coop/dev/frame_gaps.h"
#include "coop/dev/set_clock.h"
#include "coop/player/guest_view.h"
#include "coop/player/players_registry.h"
#include "coop/props/fireext_sync.h"
#include "coop/props/prop_drive_host.h"
#include "coop/world/spooker_sync.h"

#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/greenfire.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::own_roll_drill {
namespace {

using namespace detail;

namespace CF  = coop::config;
namespace DM  = coop::dev::drill_marker;
namespace DS  = coop::dev::drill_stage;
namespace E   = ue_wrap::engine;
namespace GF  = ue_wrap::greenfire;
namespace GP  = ue_wrap::growing_plant;
namespace PDH = coop::prop_drive_host;
namespace PL  = coop::players;
namespace PS  = harness::autotest::peer_signal;
namespace SP  = coop::spooker_sync;
namespace TU  = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr float    kFlownCm = 150.f;       // a push this far moved the prop
constexpr float    kSameCm = 50.f;         // two games' places of one prop
// Calls of `launch` for each of the step's two events, and how many one step makes. Most come to push nothing (a prop
// drawn here, or wider than tall), and most pushes are a nudge: the game draws their strength to the eighth power.
constexpr uint32_t kRolls = 3000;
constexpr int      kRollsAStep = 5;
constexpr int      kNudgeLooks = 5;        // a prop still within kNudgeCm after this many looks was only nudged
constexpr float    kNudgeCm = 10.f;
constexpr int      kMostLooks = 300;       // a pushed prop that never lies still is let go, and the rolls go on
constexpr uint32_t kRays = 60;             // rays of the guest's spray with no fall of the count are a FAIL
constexpr int      kPlantTicks = 200;

ue_wrap::CachedObjRef g_fire;  // the host's

// The guest's answer to `command`, or a verdict is said.
bool Do(const std::string& command, int seconds, std::string& reply) {
    return TU::Ask(command, seconds, reply) == TU::Answer::Ok;
}
bool Do(const std::string& command, int seconds) {
    std::string reply;
    return Do(command, seconds, reply);
}
// `command` with the host's marker behind all it has sent: `<verb> <mark> <rest>`.
bool DoBehind(const char* verb, const std::string& rest, int seconds = 60) {
    const uint32_t mark = TU::Mark(DM::Tag::kOwnRoll);
    return mark && Do(TU::Text("%hs %u %hs", verb, mark, rest.c_str()), seconds);
}

bool SetHour(int hour) {
    TU::OnGT([&] { coop::dev::set_clock::SetClock(kDay, hour, 0); });
    if (TU::Poll("the host's clock", 30, [&] {
            int h = -1, m = -1, day = -1;
            float sun = 0.f;
            return coop::dev::set_clock::ReadCurrent(h, m, day, sun) && day == kDay && h == hour;
        }))
        return true;
    TU::Invalid("the clock did not take day %d, %d:00 (net.cheats=1 is needed)", kDay, hour);
    return false;
}

// The host alone, at the base: the clock at day 8, 00:00 and stopped, the level's spawner ticked until its fire stands and
// then left unticked (at any other hour its tick removes the fire), and 120 touches on it.
bool Raise() {
    TU::StepIs("fire");
    bool moved = false;
    TU::OnGT([&] { moved = ToBase(); });
    if (!moved) return TU::Invalid("the host was not put at the base"), false;
    if (!SetHour(0)) return false;
    ue_wrap::CachedObjRef spawner;
    TU::OnGT([&] {
        ue_wrap::daynightcycle::WriteTimeScale(0.f);
        spawner.Set(First(GF::kSpawnerClass));
    });
    if (!spawner.Raw()) return TU::Invalid("the level has no green fire spawner"), false;
    if (!TU::Poll("the fire to stand", 120, [&] {
            if (void* const fire = First(GF::kClass)) {
                g_fire.Set(fire);
                return true;
            }
            CallVerb(spawner.Get(), L"ReceiveTick");
            return false;
        }))
        return TU::Invalid("the spawner's ticks raised no fire (its look test or the clock)"), false;
    bool half = false;
    TU::OnGT([&] {
        if (void* const s = spawner.Get()) E::SetActorTickEnabled(s, false);
        half = g_fire.Get() && TouchTo(g_fire.Get(), kHalf);
    });
    if (!half) return TU::Invalid("the host's fire did not take its touches"), false;
    TU::StepPassed();
    UE_LOGI("[OWNROLL-DRILL] the fire stands at half");  // the guest's launch waits on this line
    return true;
}

// The guest comes late and has the fire by its element, once, at the host's count. The element, or 0 with the verdict said.
uint32_t Join() {
    TU::StepIs("join");
    uint32_t eid = 0;
    TU::OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        eid = EidOf(g_fire.Get());
    });
    if (!eid) return TU::Fail("the host's fire has no element: no guest can be sent it"), 0u;
    if (!DS::GuestAlive()) return 0;
    const uint32_t mark = TU::Mark(DM::Tag::kOwnRoll);
    std::string reply;
    if (!mark || !Do(TU::Text("fire %u %u", eid, mark), 120, reply)) return 0;
    int left = -1;
    size_t count = 0;
    if (sscanf_s(reply.c_str(), "%d %zu", &left, &count) != 2)
        return TU::Fail("the guest does not have the host's fire behind the host's marker"), 0u;
    if (left != kHalf) return TU::Fail("the guest reads %d touches left, the host's fire has %d", left, kHalf), 0u;
    if (count != 1) return TU::Fail("the guest has %zu green fires where the host has one", count), 0u;
    TU::StepPassed();
    return eid;
}

bool Rows() {
    TU::StepIs("rows");
    if (!Do("rows", 120)) return false;
    TU::StepPassed();
    return true;
}

// The tree's gifts reach the guest by their keys.
bool Gifts() {
    std::vector<ue_wrap::CachedObjRef> born;
    TU::OnGT([&] {
        void* tree = First(L"prop_xmastree_C");
        FVector at{};
        if (!tree && DS::PlaceAhead(PL::Registry::Get().Local(), 300.f, at))
            tree = ue_wrap::item_spawn::Spawn(L"prop_xmastree_C", at);
        const std::vector<void*> before = Live(L"prop_xmasgift_C");
        if (!CallVerb(tree, L"spawnGifts")) return;
        for (void* gift : Live(L"prop_xmasgift_C")) {
            if (std::find(before.begin(), before.end(), gift) != before.end()) continue;
            born.emplace_back();
            born.back().Set(gift);
        }
    });
    if (born.empty()) return TU::Invalid("the tree's spawnGifts bore nothing on the host"), false;
    std::string keys;
    if (!TU::Poll("the host's gifts keyed and shared", 15, [&] {
            keys.clear();
            for (const ue_wrap::CachedObjRef& gift : born) {
                const std::wstring key = KeyOf(gift.Get());
                if (key.empty() || !EidOf(gift.Get())) return false;
                keys += (keys.empty() ? "" : " ") + Narrow(key);
            }
            return true;
        }))
        return TU::Invalid("the host's gifts never had keys and elements"), false;
    return DoBehind("has", "prop_xmasgift_C " + keys);
}

// A sugarcane the level's grower plants (each tick after its first plants one time in four, on sand or gravel).
bool Sugarcane() {
    std::string key;
    bool grower = true;
    for (int i = 0; i < kPlantTicks && grower && key.empty(); ++i) {
        TU::OnGT([&] {
            void* const g = First(L"sugarcaneGrower_C");
            if (!g) {
                grower = false;
                return;
            }
            const std::vector<void*> before = Live(L"growingPlant_C");
            CallVerb(g, L"ReceiveTick");
            for (void* plant : Live(L"growingPlant_C"))
                if (std::find(before.begin(), before.end(), plant) == before.end()) key = Narrow(GP::Key(plant));
        });
    }
    if (!grower) return TU::Invalid("the level has no sugarcane grower"), false;
    if (key.empty()) return TU::Invalid("%d ticks of the grower planted nothing", kPlantTicks), false;
    return DoBehind("plant", key);
}

// The altar's mound at 3:00.
bool Mound() {
    std::vector<void*> before;
    TU::OnGT([&] { before = Live(L"dirthole_item_C"); });
    if (!SetHour(3)) return false;
    FVector at{};
    bool spawner = true;
    if (!TU::Poll("the altar's mound", 30, [&] {
            for (void* m : Live(L"dirthole_item_C"))
                if (std::find(before.begin(), before.end(), m) == before.end()) return E::TryGetActorLocation(m, at);
            void* const s = First(L"furfurAltarSpawner_C");
            spawner = s != nullptr;
            CallVerb(s, L"ReceiveTick");
            return false;
        }))
        return TU::Invalid(spawner ? "the altar's ticks made no mound at 3:00" : "the level has no altar spawner"), false;
    return DoBehind("mound", TU::Text("%.2f %.2f %.2f", at.X, at.Y, at.Z));
}

// A rock the guest throws into an air box stood near the base, on both games, becomes the host's rune on both.
bool Rune() {
    FVector floor{};
    bool open = false, stood = false;
    TU::OnGT([&] {
        open = OpenSpot(floor);
        stood = open && StandRuneBox(floor);
    });
    if (!open) return TU::Invalid("no level open ground near the base for an air box"), false;
    if (!stood) return TU::Invalid("the host could not stand an air box"), false;
    if (!DS::Frames(5)) return TU::Invalid("no frames were counted"), false;
    std::vector<void*> before;
    TU::OnGT([&] { before = Live(kRuneClass); });
    if (!Do(TU::Text("rune %.1f %.1f %.1f", floor.X, floor.Y, floor.Z), 900)) return false;
    std::string rune;
    bool seen = false, rock = false;
    if (!TU::Poll("the host's rune", 60, [&] {
            for (void* r : Live(kRuneClass)) {
                if (std::find(before.begin(), before.end(), r) != before.end()) continue;
                // The overlap body that makes the rune destroys the rock, so one read as the rune is first seen decides.
                if (!seen) rock = ByKey(L"prop_C", kRockKey) != nullptr;
                seen = true;
                if (EidOf(r)) rune = Narrow(KeyOf(r));
            }
            return !rune.empty();
        }))
        return TU::Invalid("no rune was born on the host: the guest's rock was not seen in the box"), false;
    if (rock) return TU::Fail("the host's copy of the rock outlived its rune"), false;
    return DoBehind("has", Narrow(kRuneClass) + " " + rune) && DoBehind("gone", "prop_C " + Narrow(kRockKey));
}

bool Cross() {
    TU::StepIs("cross");
    if (!Gifts() || !Sugarcane() || !Mound() || !Rune()) return false;
    TU::StepPassed();
    return true;
}

// ---- the flying prop ----

// The host's rolls of the level's flying prop for the guest: until one flew far and one was refused for the guest's view.
struct Rolls {
    uint32_t flyCalls = 0, viewCalls = 0;
    bool watching = false, flew = false, inView = false, done = false;
    ue_wrap::CachedObjRef prop, refused;  // the one that flew; the one the last roll was refused a push at
    FVector start{}, at{}, stoodAt{};     // and where the refused one stood
    int quiet = 0, looks = 0;
    std::string wrong;                    // a failed check, for the caller to say
};

// One step of them: a roll, or a look at the prop the last one pushed until it rests. Game thread.
void RollStep(Rolls& r, void* spooker) {
    if (void* const prop = r.refused.Get()) {  // a step after its roll: a push that was refused has moved nothing
        FVector now{};
        r.refused.Reset();
        if (E::TryGetActorLocation(prop, now) && Distance(now, r.stoodAt) > kRestCm) {
            r.wrong = TU::Text("a prop whose push was refused moved %.1f cm", Distance(now, r.stoodAt));
            r.done = true;
            return;
        }
    }
    if (r.watching) {
        void* const prop = r.prop.Get();
        FVector now{};
        ++r.looks;
        if (r.looks >= kMostLooks || (r.looks == kNudgeLooks && E::TryGetActorLocation(prop, now) &&
                                      Distance(now, r.start) < kNudgeCm)) {
            r.watching = false;
        } else if (prop && PDH::IsDriven(prop)) {
            r.quiet = 0;
        } else if (!prop || AtRest(prop, r.at, r.quiet)) {
            r.watching = false;
            r.flew = prop && Distance(r.at, r.start) >= kFlownCm;
        }
        return;
    }
    uint32_t& calls = r.flew ? r.viewCalls : r.flyCalls;
    if ((r.flew && r.inView) || calls >= kRolls) {
        r.done = true;
        return;
    }
    SP::Roll roll{};
    for (int i = 0; i < kRollsAStep && roll.push == SP::Push::None; ++i) {
        SP::DevForceNextPick(1);
        if (!CallVerb(spooker, L"launch")) return;
        ++calls;
        roll = SP::DevLastRoll();
    }
    if (roll.slot != 1 || !roll.from) return;
    if (roll.push == SP::Push::InView) {
        // Counted for a prop that lay still, so that its next read tells a push from a motion of its own.
        if (PDH::IsDriven(roll.prop) || !coop::dev::drill_ground::Quiet(roll.prop)) return;
        r.inView = true;
        r.refused.Set(roll.prop);
        r.stoodAt = *roll.from;
        return;
    }
    if (roll.push != SP::Push::Flew) return;
    if (r.flew) {  // the second part: asked here too, no push is let through at a prop the guest looks toward
        if (coop::guest_view::SlotLooksToward(1, *roll.from, SP::kLaunchRadiusCm)) {
            r.wrong = "a prop the guest looked toward was pushed";
            r.done = true;
        }
        return;
    }
    FVector at{};
    if (!E::TryGetActorLocation(roll.prop, at)) return;
    r.prop.Set(roll.prop);
    r.start = r.at = at;
    r.quiet = r.looks = 0;
    r.watching = true;
}

bool Prop() {
    TU::StepIs("prop");
    if (!Do("tobase", 900)) return false;
    ue_wrap::CachedObjRef spooker;
    TU::OnGT([&] { spooker.Set(First(L"spooker_C")); });
    if (!spooker.Raw()) return TU::Invalid("the level has no spooker"), false;
    Rolls r;
    bool told = false;
    std::string reply;
    const int walk = TU::Send("walk");
    const auto roll = [&] {
        if (!r.done) TU::OnGT([&] { RollStep(r, spooker.Get()); });
        if (!r.wrong.empty())
            TU::Fail("%s", r.wrong.c_str());
        else if (r.done && !told)
            told = TU::Mark(DM::Tag::kOwnRoll) != 0;  // the guest stops walking
    };
    if (TU::Await(walk, 600, reply, [] { return false; }, roll) != TU::Answer::Ok) return false;
    UE_LOGI("[OWNROLL-DRILL] %u rolls to a flight, %u more to a look", r.flyCalls, r.viewCalls);
    if (!r.flew) return TU::Invalid("no prop flew %.0f cm in %u rolls", kFlownCm, r.flyCalls), false;
    if (!r.inView) return TU::Invalid("no roll chose a prop the guest looked toward"), false;
    int quiet = 0;
    FVector at{};
    if (!TU::Poll("the flown prop at rest", 30, [&] {
            void* const prop = r.prop.Get();
            return prop && !PDH::IsDriven(prop) && AtRest(prop, at, quiet);
        }))
        return TU::Invalid("the flown prop never rested on the host"), false;
    uint32_t eid = 0;
    TU::OnGT([&] { eid = EidOf(r.prop.Get()); });
    if (!eid) return TU::Invalid("the flown prop has no element"), false;
    const uint32_t mark = TU::Mark(DM::Tag::kOwnRoll);
    if (!mark || !Do(TU::Text("propat %u %u", mark, eid), 60, reply)) return false;
    FVector theirs{};
    if (sscanf_s(reply.c_str(), "%f %f %f", &theirs.X, &theirs.Y, &theirs.Z) != 3)
        return TU::Fail("the guest has no copy of the flown prop"), false;
    const float apart = Distance(at, theirs);
    if (apart > kSameCm) return TU::Fail("the flown prop rests %.0f cm apart on the two games", apart), false;
    TU::StepPassed();
    return true;
}

// ---- the fire ----

bool Spray(uint32_t eid) {
    TU::StepIs("spray");
    uint32_t mine = 0;
    TU::OnGT([&] { mine = coop::fireext_sync::dev::RaysCast(1); });
    bool told = false;
    std::string reply;
    const int spray = TU::Send(TU::Text("spray %u", eid));
    const auto watch = [&] {
        if (told) return;
        int32_t left = -1;
        uint32_t rays = 0;
        TU::OnGT([&] {
            left = Left(g_fire.Get());
            rays = coop::fireext_sync::dev::RaysCast(1) - mine;
        });
        if (left >= 0 && left < kHalf) {
            UE_LOGI("[OWNROLL-DRILL] the count fell to %d after %u rays", left, rays);
            told = TU::Mark(DM::Tag::kOwnRoll) != 0;  // the guest's spray ends
        } else if (rays >= kRays) {
            TU::Fail("%u rays cast from the guest's puppet and the host's fire still has %d touches left", rays, left);
        }
    };
    if (TU::Await(spray, 900, reply, [] { return false; }, watch) != TU::Answer::Ok) return false;
    if (!told) return TU::Invalid("the guest's spray ended before the host's count fell"), false;
    if (std::atoi(reply.c_str()) <= 0) return TU::Fail("the guest's copy refused none of its own spray's touches"), false;
    TU::StepPassed();
    return true;
}

// The count to 8, which the guest reads; then to none, and the host's fire ended at once, so its destroy reaches the guest
// inside the copy's own ending.
bool End(uint32_t eid) {
    TU::StepIs("end");
    bool low = false;
    TU::OnGT([&] { low = g_fire.Get() && TouchTo(g_fire.Get(), kLow); });
    if (!low) return TU::Invalid("the host's fire did not take its touches down to %d", kLow), false;
    const uint32_t mark = TU::Mark(DM::Tag::kOwnRoll);
    std::string reply;
    if (!mark || !Do(TU::Text("read %u %u", eid, mark), 60, reply)) return false;
    const int left = std::atoi(reply.c_str());
    if (left != kLow) return TU::Fail("the guest reads %d touches left, the host's fire has %d", left, kLow), false;
    if (!Do(TU::Text("armend %u", eid), 60)) return false;
    bool out = false;
    TU::OnGT([&] {
        void* const fire = g_fire.Get();
        out = fire && TouchTo(fire, 0) && CallVerb(fire, L"K2_DestroyActor");
    });
    if (!out) return TU::Invalid("the host's fire was not put out and ended"), false;
    const uint32_t behind = TU::Mark(DM::Tag::kOwnRoll);
    if (!behind || !Do(TU::Text("ended %u", behind), 180)) return false;
    TU::StepPassed();
    return true;
}

void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !Raise()) return;
    const uint32_t eid = Join();
    if (!eid || !Rows() || !Cross() || !Prop() || !Spray(eid) || !End(eid)) return;
    TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    if (CF::ResolveEnum(coop::config_registry::rows::own_roll_drill) == "off") return 0;
    TU::Open("ownroll", "ownroll");
    TU::OnGT([] { coop::dev::frame_gaps::Start(); });
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "", [] {}, &detail::RunCommand);
    else
        Play();
    return 0;
}

}  // namespace coop::dev::own_roll_drill
