// coop/dev/easter_drill.cpp -- see coop/dev/easter_drill.h. Here: the thread, the watches, the set-up and what is put
// back, the guest's command loop and what the parts use; the legs are easter_drill_talk.cpp and easter_drill_angry.cpp.

#include "coop/dev/easter_drill.h"

#include "drill_creature_stage.h"   // the players stood ready (src-local)
#include "drill_turns.h"            // the turns and the verdict (src-local)
#include "easter_drill_internal.h"  // what the parts share (src-local)

#include "coop/creatures/creature_hit.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/director/peer_stand.h"
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/world_actor.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_easter.h"
#include "coop/session/teleport_client.h"
#include "coop/world/easter_laser_show.h"
#include "coop/world/easter_sync.h"
#include "coop/world/world_actor_sync.h"
#include "harness/autotest.h"  // IsClientRole

#include "ue_wrap/actors/ominous_bunny.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_mode.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace coop::dev::easter_drill {
namespace {

namespace B  = ue_wrap::ominous_bunny;
namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace ES = coop::easter_sync;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

UE_FACT_FN(kRowZoneRun, "easter_drill", L"easterZone_C", L"PlayAnimation", Declared);
UE_FACT_FN(kRowAward, "easter_drill", L"save_main_C", L"progressAchievement", Declared);
constexpr int kTagZone = 0x45445200, kTagAward = 0x45445201;  // 'EDR' and the watch's index

constexpr const char* kRejoin = "rejoin";
constexpr const wchar_t* kAchievement = L"easterComplete";
constexpr float kNearCm = 300.f;       // a bunny from the player it is put beside
constexpr float kApartCm = 50.f;       // the players nearer than this have no side away from each other
constexpr const wchar_t* kLoot[] = {B::kEggClass, L"prop_equipment_bunnyears_C", L"prop_notebook_paper_u_C"};

bool g_watched = false;
uint32_t g_awards = 0;
uint32_t g_zoneRuns = 0;
ue_wrap::CachedObjRef g_bunny;     // HOST
std::vector<void*> g_kept;         // HOST: the loot that stood before the run, compared and never read

void OnZonePost(const sg::Call&) { ++g_zoneRuns; }

// The achievement is this PC's own profile's: no run may give it.
sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset sName{L"achievement"};
    const int32_t off = c.locals ? sName.Of(c.function) : -1;
    if (off < 0) return sg::Verdict::Run;
    R::FName name{};
    std::memcpy(&name, c.locals + off, sizeof(name));
    if (R::ToString(name) != kAchievement) return sg::Verdict::Run;
    ++g_awards;
    UE_LOGI("easter_drill: the Easter achievement's call cancelled (%u)", g_awards);
    return sg::Verdict::Cancel;
}

void Register() {
    const bool zone = sg::WatchName(kRowZoneRun, kTagZone, nullptr, &OnZonePost);
    const bool award = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    g_watched = zone && award;
    angry::Register();
}

// The game's own gate of the zone, lib_C::hasAchievement.
bool ReadHasAchievement(bool& has) {
    void* const lib = R::FindClass(L"lib_C");
    void* const cdo = R::FindClassDefaultObject(L"lib_C");
    ue_wrap::ParamFrame f(lib ? R::FindFunction(lib, L"hasAchievement") : nullptr);
    if (!cdo || !f.valid() || !f.Set<R::FName>(L"achievement", ue_wrap::fname_utils::StringToFName(kAchievement)) ||
        !f.Set<void*>(L"__WorldContext", Me()) || !ue_wrap::Call(cdo, f))
        return false;
    has = f.Get<bool>(L"ReturnValue");
    return true;
}

bool PlaceOf(bool byGuest, FVector& at, ue_wrap::FRotator& outward) {
    void* const puppet = DS::Puppet();
    FVector mine{}, guest{};
    if (!Me() || !puppet || !E::TryGetActorLocation(Me(), mine) || !E::TryGetActorLocation(puppet, guest)) return false;
    const FVector beside = byGuest ? guest : mine, other = byGuest ? mine : guest;
    const float dx = beside.X - other.X, dy = beside.Y - other.Y, len = std::sqrt(dx * dx + dy * dy);
    if (len < kApartCm) return false;
    at = {beside.X + dx / len * kNearCm, beside.Y + dy / len * kNearCm, beside.Z};
    outward = coop::director::LookAt(beside, at);
    outward.Pitch = 0.f;
    return true;
}

// How far apart the two players stand, on the level; below 0 when either does not read. Game thread.
float Apart() {
    void* const puppet = DS::Puppet();
    FVector mine{}, guest{};
    if (!Me() || !puppet || !E::TryGetActorLocation(Me(), mine) || !E::TryGetActorLocation(puppet, guest)) return -1.f;
    return std::hypot(mine.X - guest.X, mine.Y - guest.Y);
}

// HOST: both players of a fresh game begin at the KPP gate, one on the other. The host goes to a proven stand beside the
// guest, so that each has a side away from the other.
bool StandApart() {
    bool sent = false;
    if (TU::Poll("the two players to stand apart", 60, [&] {
            const float apart = Apart();
            if (apart < 0.f) return false;
            if (apart >= 2.f * kApartCm) return true;
            FVector mine{}, guest{};
            if (sent || !E::TryGetActorLocation(Me(), mine) || !E::TryGetActorLocation(DS::Puppet(), guest)) return false;
            for (const coop::director::PeerStand& s : coop::director::PeerStands(Me(), mine, guest)) {
                if (s.slot != 1) continue;
                sent = coop::teleport_client::ApplyLocally({s.at.X, s.at.Y, s.at.Z, 0.f, 0.f, 0.f});
                break;
            }
            return false;
        }))
        return true;
    TU::Invalid("the two players could not be stood apart");
    return false;
}

// HOST, game thread: the gate that says this world cannot be measured, or null.
const char* SetUp() {
    namespace GM = ue_wrap::game_mode;
    if (!g_watched) return "a watch of the drill's was refused";
    if (!B::Zone()) return "no easter zone in this world";
    if (LiveOf(L"easterEggSpawn_C").empty()) return "no egg place in this world";
    GM::Holidays holidays;
    if (!GM::ReadHolidays(ue_wrap::world_singleton::Gamemode(), holidays) || !holidays.easter)
        return "isEaster did not read true (world.holidays=easter, enableHolidays=1)";
    bool has = false;
    if (!ReadHasAchievement(has)) return "the host's achievements did not read";
    if (has) return "the host already has the Easter achievement";
    if (!B::Bunnies().empty() || !B::AngryBunnies().empty()) return "a bunny already stands";
    FVector at{};
    ue_wrap::FRotator outward{};
    if (!PlaceOf(true, at, outward)) return "the two players stand in one place";
    for (const wchar_t* cls : kLoot)
        for (void* o : LiveOf(cls)) g_kept.push_back(o);
    if (!DS::GuardSelf(true)) return "the host's hold did not stand";
    return nullptr;
}

// HOST: names and holds, the bunnies, the angry ones, the lasers, the run's eggs and gifts, fire, health, guard.
void PutBack() {
    TU::OnGT([] {
        coop::creature_hit::DevNameAll(false);
        for (int s = 1; s < static_cast<int>(ES::Step::Count); ++s) ES::DevHold(static_cast<ES::Step>(s), false);
        ES::DevFar(false);
        coop::easter_laser_show::DevHold(false);
    });
    Tell("free");
    TU::OnGT([] {
        for (void* b : B::Bunnies()) PutAway(b);
        for (void* a : B::AngryBunnies()) E::DestroyActor(a);
        for (void* l : LiveOf(L"doohickeyLazer_red_C")) E::DestroyActor(l);
        for (const wchar_t* cls : kLoot)
            for (void* o : LiveOf(cls))
                if (std::find(g_kept.begin(), g_kept.end(), o) == g_kept.end()) E::DestroyActor(o);
        TU::Heal();
        DS::GuardSelf(false);
    });
    Tell("end");
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive() || !StandApart()) return;
    const char* gate = "the set-up did not run";
    TU::OnGT([&] { gate = SetUp(); });
    if (gate) return TU::Invalid("%s", gate);
    const bool passed = Tell("guard") && talk::Legs() && angry::Legs();
    PutBack();
    if (passed) TU::PassAll();
}

// GUEST: its hold once the game's own clear of startInvinc has run, which would else take it back.
std::string Guard() {
    if (!TU::Poll("the game's own clear of startInvinc", kBound, [] {
            int32_t off = -1;
            uint8_t mask = 0;
            void* const me = Me();
            return me && R::FindBoolProperty(R::ClassOf(me), L"startInvinc", off, mask) &&
                   (*(static_cast<const uint8_t*>(me) + off) & mask) == 0;
        }))
        return "INVALID startInvinc was never cleared";
    bool held = false;
    TU::OnGT([&] { held = DS::GuardSelf(true); });
    return held ? "ok" : "INVALID startInvinc would not hold";
}

std::string RunCommand(int, const std::string& command) {
    std::istringstream in(command);
    std::string verb;
    in >> verb;
    if (verb == kRejoin) return "ok";
    if (verb == "mark") {
        uint32_t token = 0;
        in >> token >> verb;
        if (!TU::AwaitMark(DM::Tag::kEaster, token)) return "INVALID the host's mark never came";
    }
    if (verb == "guard") return Guard();
    if (verb == "free") {
        TU::OnGT([] { coop::prop_act_easter::DevHoldAsk(false); });
        return "ok";
    }
    if (verb == "end") {
        TU::OnGT([] {
            TU::Heal();
            DS::GuardSelf(false);
        });
        return "ok";
    }
    std::string answer = talk::Command(verb, in);
    if (answer.empty()) answer = angry::Command(verb, in);
    return answer.empty() ? "INVALID no such command" : answer;
}

void SayReadyToRejoin() { UE_LOGI("easter_drill: guest ready to rejoin"); }

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

std::vector<void*> LiveOf(const wchar_t* cls) {
    std::vector<void*> out;
    ue_wrap::object_index::DrainAll();
    ue_wrap::world_instances::ForEach(
        cls, [](void* ctx, void* o) { static_cast<std::vector<void*>*>(ctx)->push_back(o); }, &out);
    return out;
}

uint32_t Achievements() { return g_awards; }
uint32_t ZoneRuns() { return g_zoneRuns; }

void* CopyOf(uint32_t eid) {
    coop::element::WorldActor* const el = coop::element::WaMirrors().Get(static_cast<coop::element::ElementId>(eid));
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) && B::IsBunny(actor) ? actor : nullptr;
}

bool Tell(const std::string& command) {
    const uint32_t token = TU::Mark(DM::Tag::kEaster);
    std::string answer;
    return token != 0 &&
           TU::Ask("mark " + std::to_string(token) + " " + command, kBound * 2, answer) == TU::Answer::Ok;
}

void* Bunny() { return g_bunny.Get(); }
void SetBunny(void* actor) { g_bunny.Set(actor); }

bool PlaceNear(void* actor, bool byGuest) {
    FVector at{};
    ue_wrap::FRotator outward{};
    return actor && PlaceOf(byGuest, at, outward) && E::SetActorLocationAndRotation(actor, at, outward);
}

bool NewBunny(uint32_t& eid) {
    eid = 0;
    TU::OnGT([&] {
        void* cls = ue_wrap::object_index::ClassByName(L"ominousBunny_C");
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/misc/ominousBunny.ominousBunny_C");
        FVector at{};
        ue_wrap::FRotator outward{};
        void* const bunny = cls && PlaceOf(true, at, outward) ? E::SpawnActor(cls, at) : nullptr;
        if (!bunny) return;
        SetBunny(bunny);
        eid = coop::world_actor_sync::HostEnroll(bunny);
    });
    if (!eid) return TU::Invalid("a bunny of the drill's could not be made and enrolled"), false;
    return Tell("bunny " + std::to_string(eid));
}

void PutAway(void* bunny) {
    if (!bunny) return;
    B::WriteFlags(bunny, B::SpawnedEggs(bunny), true);
    E::DestroyActor(bunny);
}

DWORD WINAPI Thread(LPVOID) {
    TU::Open("easter", "easter");
    // The watches stand before the world does.
    TU::OnGT([] { Register(); });
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, kRejoin, &SayReadyToRejoin, &RunCommand);
    else
        Lead();
    return 0;
}

}  // namespace coop::dev::easter_drill
