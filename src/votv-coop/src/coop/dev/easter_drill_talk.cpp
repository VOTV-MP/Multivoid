// coop/dev/easter_drill_talk.cpp -- see coop/dev/easter_drill.h. The legs of the ominous bunny: its rocket, the guest's
// talk, the eggs the guest gives and the goodbye the guest hears out.

#include "drill_turns.h"            // the turns and the verdict (src-local)
#include "easter_drill_internal.h"  // what the parts share (src-local)

#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_carry.h"
#include "coop/props/prop_act_easter.h"
#include "coop/props/prop_act_host.h"  // AnsweredFor
#include "coop/world/easter_sync.h"
#include "coop/world/shared_births.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"

namespace coop::dev::easter_drill::talk {
namespace {

namespace AH = coop::prop_act_host;
namespace B  = ue_wrap::ominous_bunny;
namespace ES = coop::easter_sync;
namespace HC = coop::hand_carry;
namespace PE = coop::prop_act_easter;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
namespace WA = coop::world_actor_sync;
using ue_wrap::component_calls::CallParamlessNamed;
using B::Talk;

constexpr const wchar_t* kBunnyClass = L"ominousBunny_C";
constexpr const char* kSpawnEggRow = "easter.spawnEgg";  // coop/world/spawn_authority's refusal of a guest's egg place

uint32_t g_eid = 0;  // HOST: the current bunny's element

uint32_t g_zoneBase = 0, g_bornBase = 0, g_awardBase = 0;  // GUEST
uint64_t g_layBase = 0;

int CountOf(const wchar_t* cls) { return static_cast<int>(LiveOf(cls).size()); }
int Eggs() { return CountOf(B::kEggClass); }
std::string Eid() { return std::to_string(g_eid); }

// ---- the guest ----

bool AwaitCopy(uint32_t eid) {
    return TU::Poll("the host's bunny here", kBound, [eid] { return CopyOf(eid) != nullptr; });
}

int OwnBunnies() {
    int n = 0;
    for (void* b : B::Bunnies())
        if (!WA::IsMirroredActor(b)) ++n;
    return n;
}

bool HoldsEgg() {
    void* const held = HC::LocalHeld();
    return held && B::IsEgg(held);
}

// A running talk ended as a player's step out of its sphere ends it.
bool WalkOut(void* bunny, Talk t) {
    B::StopTalk(bunny, t);
    return !B::TalkRuns(bunny, t);
}

// The goodbye heard to its end, by using it line after line (`byUse`) or by a step away in the middle of it: either way
// this guest asks the host for it.
std::string HearGoodbye(uint32_t eid, bool byUse) {
    uint32_t before = 0;
    bool runs = false;
    TU::OnGT([&] {
        void* const bunny = CopyOf(eid);
        before = PE::DevAsked(PE::Act::Goodbye);
        runs = bunny && B::TalkRuns(bunny, Talk::Collected);
        if (runs && !byUse) WalkOut(bunny, Talk::Collected);
    });
    if (!runs) return "INVALID this bunny's goodbye does not run";
    if (!TU::Poll("the goodbye's last line", kBound, [eid] {
            void* const bunny = CopyOf(eid);
            if (bunny && B::TalkRuns(bunny, Talk::Collected)) B::StartTalk(bunny, Talk::Collected);
            return !bunny || !B::TalkRuns(bunny, Talk::Collected);
        }))
        return "INVALID this bunny's goodbye never came to its end";
    bool asked = false;
    TU::OnGT([&] { asked = PE::DevAsked(PE::Act::Goodbye) > before; });
    return asked ? "ok" : "FAIL the goodbye was heard out and the host was asked for nothing";
}

// The first talk, started by a use as a player's, and stepped away from. The use of a talk already heard out winds it
// back and ends it once more, so after an ask that came to nothing the next use asks again and the one after it speaks.
std::string HearFirstTalk(void* bunny) {
    if (!bunny || !B::TalkActive(bunny, Talk::Start)) return "FAIL this bunny's first talk is not open to the guest";
    for (int use = 0; use < 2 && !B::TalkRuns(bunny, Talk::Start); ++use) B::StartTalk(bunny, Talk::Start);
    if (!B::TalkRuns(bunny, Talk::Start)) return "FAIL this bunny's first talk did not start for the guest";
    return WalkOut(bunny, Talk::Start) ? "ok" : "INVALID this bunny's first talk could not be ended";
}

std::string RocketSeen(uint32_t eid) {
    if (!TU::Poll("this zone's own bunny to be refused", kBound, [] {
            return coop::shared_births::RefusalsOf(kBunnyClass) > g_bornBase || OwnBunnies() > 0;
        }))
        return "INVALID this zone's animation never came to its bunny";
    if (!AwaitCopy(eid)) return "INVALID the host's bunny never came";
    std::string out = "ok";
    TU::OnGT([&] {
        if (ZoneRuns() != g_zoneBase + 1) out = "FAIL this zone did not run with the host's";
        else if (OwnBunnies() != 0) out = "FAIL this zone bore a bunny of its own";
    });
    return out;
}

std::string EggsSeen(int want) {
    if (!TU::Poll("the host's eggs here", kBound, [want] { return Eggs() >= want; }))
        return "INVALID the host's eggs never came";
    std::string out = "ok";
    TU::OnGT([&] {
        if (Eggs() != want) out = TU::Text("FAIL %d eggs here, %d on the host", Eggs(), want);
        else if (coop::spawn_authority::RefusalCount(kSpawnEggRow) <= g_layBase)
            out = "FAIL this machine's egg places were not refused their eggs";
    });
    return out;
}

std::string Take(const std::string& name) {
    const std::wstring wide(name.begin(), name.end());
    bool took = false;
    TU::OnGT([&] { took = coop::dev::drill_hand::TakeIntoHandNow(wide.c_str(), B::kEggClass); });
    if (!took || !TU::Poll("the egg in the hand", kBound, [] { return HoldsEgg(); }))
        return "INVALID the egg never came into the hand";
    return "ok";
}

std::string GiveHeld(const std::string& name, uint32_t eid) {
    const std::wstring wide(name.begin(), name.end());
    bool ran = false;
    TU::OnGT([&] {
        void* const bunny = CopyOf(eid);
        void* const held = HC::LocalHeld();
        ran = bunny && HoldsEgg() &&
              ue_wrap::prop_use::CallPlayerUsedOn(bunny, Me(), nullptr, {}, nullptr, held,
                                                  ue_wrap::fname_utils::StringToFName(wide));
    });
    return ran ? "ok" : "INVALID the egg could not be held to the bunny";
}

std::string Taken(uint32_t eid) {
    std::string out = "ok";
    TU::OnGT([&] {
        void* const bunny = CopyOf(eid);
        if (HoldsEgg()) out = "FAIL the egg the bunny took stayed in the hand";
        else if (!bunny || !B::CollectedEggs(bunny)) out = "FAIL this bunny does not have all its eggs";
        else if (!B::TalkActive(bunny, Talk::Collected) || !B::TalkRuns(bunny, Talk::Collected))
            out = "FAIL this bunny does not say its goodbye to the guest beside it";
    });
    return out;
}

std::string Gone(uint32_t want) {
    if (!TU::Poll("the bunny to go", kBound, [] { return B::Bunnies().empty(); }))
        return "INVALID this machine's bunny never went";
    std::string out = "ok";
    TU::OnGT([&] {
        if (!B::AngryBunnies().empty()) out = "FAIL an angry bunny came of the goodbye";
        else if (Achievements() - g_awardBase != want)
            out = TU::Text("FAIL the achievement was counted %u times here, %u wanted", Achievements() - g_awardBase, want);
    });
    return out;
}

// ---- the host ----

// HOST: `command` is an ask of the guest's, answered as granted; false with the verdict said.
bool Asked(const std::string& command, const char* what) {
    uint32_t before = 0;
    TU::OnGT([&] { before = AH::AnsweredFor(kGuest, coop::net::PropActReason::Granted); });
    if (!Tell(command)) return false;
    if (TU::Poll("the host's answer to the guest's ask", kBound,
                 [&] { return AH::AnsweredFor(kGuest, coop::net::PropActReason::Granted) > before; }))
        return true;
    TU::Invalid("%s was never granted", what);
    return false;
}

bool Launch() {
    bool ran = false;
    TU::OnGT([&] {
        void* const zone = B::Zone();
        ran = zone && CallParamlessNamed(zone, L"PlayAnimation");
    });
    if (!ran) return TU::Invalid("the zone's animation did not start"), false;
    if (TU::Poll("the zone's bunny", kBound, [] {
            const std::vector<void*> all = B::Bunnies();
            if (all.size() != 1) return false;
            SetBunny(all[0]);
            return true;
        }))
        return true;
    TU::Invalid("the zone made no bunny");
    return false;
}

bool Rocket() {
    TU::StepIs("rocket");
    TU::OnGT([] { ES::DevHold(ES::Step::Rocket, true); });
    if (!Tell("zone-base") || !Launch() || !Tell("zone-stood")) return false;
    TU::OnGT([] {
        PutAway(Bunny());
        ES::DevHold(ES::Step::Rocket, false);
    });
    if (!Tell("zone-base") || !Launch()) return false;
    TU::OnGT([] { g_eid = WA::HostEnroll(Bunny()); });
    if (!g_eid) return TU::Invalid("the zone's bunny has no element"), false;
    if (!Tell("rocket-saw " + Eid())) return false;
    bool moved = false;
    TU::OnGT([&] { moved = PlaceNear(Bunny(), true); });
    if (!moved) return TU::Invalid("the bunny could not be moved to the guest"), false;
    TU::StepPassed();
    return true;
}

bool TalkLeg() {
    TU::StepIs("talk");
    int places = 0, before = 0, after = 0;
    TU::OnGT([&] {
        places = CountOf(L"easterEggSpawn_C");
        before = Eggs();
    });
    if (!Tell("egg-base") || !Tell("hold-ask 1") || !Tell("talk " + Eid()) ||
        !Tell("eggs-still " + std::to_string(before)))
        return false;
    bool laid = false;
    TU::OnGT([&] { laid = B::SpawnedEggs(Bunny()) || Eggs() != before; });
    if (laid) return TU::Fail("the guest's talk laid eggs with its ask held"), false;
    if (!Tell("hold-ask 0") || !Asked("talk " + Eid(), "the guest's talk")) return false;
    bool spawned = false;
    TU::OnGT([&] {
        spawned = B::SpawnedEggs(Bunny());
        after = Eggs();
    });
    if (!spawned || after - before != places)
        return TU::Fail("the guest's talk laid %d eggs from %d places", after - before, places), false;
    if (!Tell("eggs " + std::to_string(after)) || !Asked("talk-again " + Eid(), "the guest's second talk")) return false;
    int again = 0;
    TU::OnGT([&] { again = Eggs(); });
    if (again != after) return TU::Fail("the second talk laid %d eggs more", again - after), false;
    if (!Tell("eggs-still " + std::to_string(after))) return false;
    TU::StepPassed();
    return true;
}

// HOST: the bunny asks for one egg only; its name in `want` and one it no longer asks for in `had`.
bool LeaveOneEgg(std::string& want, std::string& had) {
    TU::OnGT([&] {
        void* const bunny = Bunny();
        const int32_t off = bunny ? R::FindPropertyOffset(R::ClassOf(bunny), L"requiredEggs") : -1;
        struct Names { R::FName* data; int32_t num, max; };
        if (off < 0) return;
        Names& names = *reinterpret_cast<Names*>(static_cast<uint8_t*>(bunny) + off);
        if (!names.data || names.num < 2) return;
        const std::wstring first = R::ToString(names.data[0]), second = R::ToString(names.data[1]);
        want.assign(first.begin(), first.end());  // a list_props row name: ASCII
        had.assign(second.begin(), second.end());
        names.num = 1;
    });
    if (!want.empty()) return true;
    TU::Invalid("the bunny's list of eggs did not read two");
    return false;
}

bool Give(const std::string& egg, const char* what) {
    return Tell("take " + egg) && Asked("give " + egg + " " + Eid(), what);
}

// HOST: the last egg, with this host counted as far away: the bunny has all its eggs and waits to be heard.
bool GiveLast(const std::string& want) {
    TU::OnGT([] { ES::DevFar(true); });
    if (!Give(want, "the last egg")) return false;
    bool stands = false, in = false, open = false, runs = false;
    TU::OnGT([&] {
        void* const bunny = Bunny();
        stands = bunny != nullptr;
        in = B::CollectedEggs(bunny);
        open = B::TalkActive(bunny, Talk::Collected);
        runs = B::TalkRuns(bunny, Talk::Collected);
        ES::DevFar(false);
    });
    if (!stands) return TU::Fail("the bunny went with the last egg, its goodbye heard by nobody"), false;
    if (!in) return TU::Fail("the guest's last egg left the bunny asking"), false;
    if (!open || runs)
        return TU::Fail("the goodbye is %s on a host out of its hearing", runs ? "spoken" : "not open"), false;
    return Tell("taken " + Eid());
}

bool Egg() {
    TU::StepIs("egg");
    std::string want, had;
    if (!LeaveOneEgg(want, had) || !Give(had, "an egg the bunny had") || !Tell("stays")) return false;
    TU::OnGT([] { ES::DevHold(ES::Step::Goodbye, true); });  // the next leg's, set before a talk of it can end
    if (!GiveLast(want)) return false;
    TU::StepPassed();
    return true;
}

// HOST: the guest hears the goodbye out, `how` being "use" or "leave"; the bunny goes on both, and the guest's gate has
// counted `want` calls.
bool HeardOut(const char* how, uint32_t want) {
    if (!Tell("ach-base") || !Asked("hear " + Eid() + " " + how, "the goodbye the guest heard out")) return false;
    size_t left = 0, angry = 0;
    TU::OnGT([&] { left = B::Bunnies().size(); });
    if (left) return TU::Fail("the host's bunny stayed after the guest's goodbye"), false;
    if (!Tell("gone " + std::to_string(want))) return false;
    TU::OnGT([&] { angry = B::AngryBunnies().size(); });
    if (angry) return TU::Fail("an angry bunny came of the goodbye on the host"), false;
    return true;
}

bool Goodbye() {
    TU::StepIs("goodbye");
    if (!HeardOut("use", 0)) return false;
    TU::OnGT([] { ES::DevHold(ES::Step::Goodbye, false); });
    if (!NewBunny(g_eid)) return false;
    bool ran = false;
    TU::OnGT([&] { ran = CallParamlessNamed(Bunny(), L"fin") && B::SpawnedEggs(Bunny()); });
    if (!ran) return TU::Invalid("the host's second bunny laid nothing"), false;
    std::string want, had;
    if (!LeaveOneEgg(want, had) || !GiveLast(want) || !HeardOut("leave", 1)) return false;
    TU::StepPassed();
    return true;
}

}  // namespace

std::string Command(const std::string& verb, std::istringstream& in) {
    uint32_t n = 0;
    std::string name;
    if (verb == "bunny") {
        in >> n;
        return AwaitCopy(n) ? "ok" : "INVALID the host's bunny never came";
    }
    if (verb == "zone-base") {
        TU::OnGT([] {
            g_zoneBase = ZoneRuns();
            g_bornBase = coop::shared_births::RefusalsOf(kBunnyClass);
        });
        return "ok";
    }
    if (verb == "zone-stood") {
        bool ran = false;
        TU::OnGT([&] { ran = ZoneRuns() != g_zoneBase; });
        return ran ? "FAIL this zone ran with the step held" : "ok";
    }
    if (verb == "rocket-saw") {
        in >> n;
        return RocketSeen(n);
    }
    if (verb == "egg-base") {
        TU::OnGT([] { g_layBase = coop::spawn_authority::RefusalCount(kSpawnEggRow); });
        return "ok";
    }
    if (verb == "hold-ask") {
        in >> n;
        TU::OnGT([n] { coop::prop_act_easter::DevHoldAsk(n != 0); });
        return "ok";
    }
    if (verb == "talk") {
        in >> n;
        std::string out;
        TU::OnGT([&] { out = HearFirstTalk(CopyOf(n)); });
        return out;
    }
    if (verb == "talk-again") {  // its end once more, as of a guest who heard it out beside the first
        in >> n;
        bool ran = false;
        TU::OnGT([&] {
            void* const bunny = CopyOf(n);
            ran = bunny && CallParamlessNamed(bunny, L"fin");
        });
        return ran ? "ok" : "INVALID this bunny's talk could not be ended";
    }
    if (verb == "eggs-still") {
        int want = 0, here = 0;
        in >> want;
        TU::OnGT([&] { here = Eggs(); });
        return here == want ? "ok" : TU::Text("FAIL %d eggs here, %d wanted", here, want);
    }
    if (verb == "eggs") {
        int want = 0;
        in >> want;
        return EggsSeen(want);
    }
    if (verb == "take") {
        in >> name;
        return Take(name);
    }
    if (verb == "give") {
        in >> name >> n;
        return GiveHeld(name, n);
    }
    if (verb == "stays") {
        bool held = false;
        TU::OnGT([&] { held = HoldsEgg(); });
        return held ? "ok" : "FAIL an egg the bunny had left the hand";
    }
    if (verb == "taken") {
        in >> n;
        return Taken(n);
    }
    if (verb == "ach-base") {
        TU::OnGT([] { g_awardBase = Achievements(); });
        return "ok";
    }
    if (verb == "hear") {
        in >> n >> name;
        return HearGoodbye(n, name == "use");
    }
    if (verb == "gone") {
        in >> n;
        return Gone(n);
    }
    return {};
}

bool Legs() { return Rocket() && TalkLeg() && Egg() && Goodbye(); }

}  // namespace coop::dev::easter_drill::talk
