// coop/dev/story_drill.cpp -- see coop/dev/story_drill.h. Here: the thread, the guest's command loop, what the parts
// use and the order of the arm `world`; its parts are story_drill_events.cpp and story_drill_ship.cpp, and the arm
// `halloween` is story_drill_halloween.cpp.

#include "coop/dev/story_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)
#include "story_drill_internal.h"  // what the parts share (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_world_enum.h"  // the birth catch's queue
#include "coop/element/class_load_wait.h"   // a copy still to be made
#include "coop/element/mirror_managers.h"   // WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/active_events.h"
#include "ue_wrap/world/world_instances.h"

namespace coop::dev::story_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;

constexpr const char* kRejoin = "rejoin";

bool g_halloween = false;  // this run's arm, set before the turns begin

void Count(void* n, void*) { ++*static_cast<int*>(n); }

std::string RunCommand(int, const std::string& command) {
    std::istringstream in(command);
    std::string verb;
    in >> verb;
    if (verb == kRejoin) return "ok";
    if (verb == "mark") {
        uint32_t token = 0;
        in >> token >> verb;
        if (!TU::AwaitMark(DM::Tag::kStory, token)) return "INVALID the host's mark never came";
    }
    std::string answer;
    if (g_halloween) {
        answer = halloween::Command(verb, in);
    } else {
        answer = events::Command(verb, in);
        if (answer.empty()) answer = ship::Command(verb, in);
    }
    if (answer.empty()) answer = DS::GuestCommand(verb);
    return answer.empty() ? "INVALID no such command" : answer;
}

void SayReadyToRejoin() { UE_LOGI("story_drill: guest ready to rejoin"); }

// ---- the arm `world`, on the host ----

// The guest leaves once and comes again to what both parts left.
bool Join() {
    TU::StepIs("join");
    if (!events::PrepareJoin() || !ship::PrepareJoin() || !RejoinGuest()) return false;
    if (!events::CheckJoin() || !ship::CheckJoin()) return false;
    TU::StepPassed();
    return true;
}

void LeadWorld() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    bool eventsUp = false, shipUp = false, guarded = false;
    TU::OnGT([&] {
        eventsUp = events::SetUp();
        shipUp = eventsUp && ship::SetUp();
        guarded = shipUp && DS::GuardSelf(true);
    });
    if (!eventsUp) return TU::Invalid("no church, a salt pile already there, or the throw's watch refused");
    if (!shipUp)
        return TU::Invalid("a watch refused, no ship or cave, the ship already up, a player by the cave, or no clock");
    if (!guarded) TU::Invalid("the host's hold did not stand");

    const bool passed = guarded && TU::Asked("ready", kBound) && TU::Asked("guard", kBound) && events::Legs() &&
                        ship::Legs() && Join();

    events::PutBack();
    ship::PutBack();
    TU::OnGT([] { DS::GuardSelf(false); });
    if (passed) TU::PassAll();
}

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

void* SpawnAt(const wchar_t* cls, const wchar_t* path, const ue_wrap::FVector& at) {
    void* klass = ue_wrap::object_index::ClassByName(cls);
    if (!klass) klass = ue_wrap::asset_load::LoadObjectByPath(path);
    return klass ? E::SpawnActor(klass, at) : nullptr;
}

void End(void* actor) {
    TU::OnGT([&] {
        if (actor && R::IsLive(actor)) E::DestroyActor(actor);
    });
}

int Events() {
    int32_t n = -1;
    return ue_wrap::active_events::EnsureResolved() && ue_wrap::active_events::ReadCount(n) ? n : -1;
}

bool Born(void* actor, bool held, uint32_t& eid) {
    eid = 0;
    const bool came = TU::Poll("the host's birth", kBound, [&] {
        if (held) return coop::npc_world_enum::PendingExSpawnCount() == 0;
        const coop::element::ElementId id = coop::element::Registry::Get().EidForActor(actor);
        if (id == coop::element::kInvalidId) return false;
        eid = static_cast<uint32_t>(id);
        return true;
    });
    if (!came) TU::Invalid("the host's actor was never enrolled");
    return came;
}

int Instances(const wchar_t* cls) {
    int n = 0;
    ue_wrap::world_instances::ForEach(cls, &Count, &n);
    return n;
}

int Copies(const wchar_t* cls, uint32_t eid) {
    if (!eid) return Instances(cls);
    coop::element::WorldActor* const el = coop::element::WaMirrors().Get(eid);
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) && R::NameEquals(R::NameOf(R::ClassOf(actor)), cls) ? 1 : 0;
}

bool Landed(uint32_t eid) {
    return !eid || TU::Poll("a copy's class to load", kBound, [eid] {
        return !coop::element::class_load_wait::IsParked("WorldActorSpawn", eid);
    });
}

bool Tell(const std::string& command, std::string& answer) {
    const uint32_t token = TU::Mark(DM::Tag::kStory);
    return token != 0 &&
           TU::Ask("mark " + std::to_string(token) + " " + command, kBound, answer) == TU::Answer::Ok;
}

bool RejoinGuest() {
    std::string answer;
    if (TU::Ask(kRejoin, kBound, answer) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest to leave", 600,
                  [] { return !harness::session_runtime::Session().IsSlotWorldReady(kGuest); }))
        return TU::Invalid("the guest never left"), false;
    return DS::GuestAlive();
}

DWORD WINAPI Thread(LPVOID) {
    TU::Open("story", "story");
    g_halloween = coop::config::ResolveEnum(coop::config_registry::rows::story_drill) == "halloween";
    // The arm's watches stand before the world does: what they refuse or count happens as it loads and as a join ends.
    TU::OnGT([] {
        if (g_halloween)
            halloween::Register();
        else
            ship::Register();
    });
    if (harness::autotest::IsClientRole())
        TU::RunGuest(g_halloween ? &halloween::GuestReady : &DS::GuestReady, kRejoin, &SayReadyToRejoin, &RunCommand);
    else if (g_halloween)
        halloween::Lead();
    else
        LeadWorld();
    return 0;
}

}  // namespace coop::dev::story_drill
