// coop/dev/ghost_car_drill.cpp -- see coop/dev/ghost_car_drill.h.

#include "coop/dev/ghost_car_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/class_load_wait.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/host_spawn_watcher.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::ghost_car_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr const wchar_t* kBoxClass = L"ghostcarSpawner_C";
constexpr const wchar_t* kCarClass = L"ghostcar_C";
constexpr const wchar_t* kBoxEntered =
    L"BndEvt__ghostcarSpawner_spawn_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
constexpr const wchar_t* kCarTouches =
    L"BndEvt__ghostcar_StaticMesh1_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
constexpr float kDownCm = 600.f;    // the guest stands this far down the road from the box, the way the car drives
constexpr float kSlope = 0.24f;     // the road falls this much a centimetre there
constexpr float kSpeed = 600.f;     // a car that drove past is turned back at this; it knocks a player down above 250
constexpr float kThereCm = 250.f;   // a body this near the stand is on it
constexpr float kLevelCm = 150.f;   // the road is found within this of the height reckoned from the box

// This world's instances of `cls`, the first in `one`. Game thread.
int Count(const wchar_t* cls, void*& one) {
    struct Seen { int n = 0; void* one = nullptr; } seen;
    ue_wrap::world_instances::ForEach(
        cls,
        [](void* ctx, void* obj) {
            Seen& s = *static_cast<Seen*>(ctx);
            if (s.n++ == 0) s.one = obj;
        },
        &seen);
    one = seen.one;
    return seen.n;
}

// Something enters the first box: its own overlap handler, which reads none of its arguments. Game thread.
bool EnterBox() {
    void* box = nullptr;
    if (Count(kBoxClass, box) == 0) return false;
    ue_wrap::ParamFrame f(R::FindFunction(R::ClassOf(box), kBoxEntered));
    return f.valid() && ue_wrap::Call(box, f);
}

int Cars() {
    int n = 0;
    TU::OnGT([&] {
        void* one = nullptr;
        n = Count(kCarClass, one);
    });
    return n;
}

// Whether this machine's own player lies in a ragdoll: 1, 0, or -1 while that cannot be read.
int Down() {
    int down = -1;
    TU::OnGT([&] {
        bool ragdoll = false, dead = false;
        if (ue_wrap::engine::ReadMainPlayerRagdollState(PL::Registry::Get().Local(), ragdoll, dead)) down = ragdoll ? 1 : 0;
    });
    return down;
}

std::string RunCommand(int, const std::string& command) {
    if (command == "box") {
        bool ran = false;
        TU::OnGT([&] { ran = EnterBox(); });
        return ran ? "ok" : "INVALID the guest's world has no ghost car box, or its handler did not run";
    }
    FVector to{};
    if (std::sscanf(command.c_str(), "at %f %f %f", &to.X, &to.Y, &to.Z) == 3) {
        const bool there = TU::Poll("to arrive on the road", 30, [&] {
            FVector at{};
            void* const me = PL::Registry::Get().Local();
            return me && E::TryGetActorLocation(me, at) && std::hypot(at.X - to.X, at.Y - to.Y, at.Z - to.Z) < kThereCm;
        });
        return there ? "ok" : "INVALID the guest never arrived on the road";
    }
    uint32_t mark = 0, eid = 0;
    if (std::sscanf(command.c_str(), "fell %u", &mark) == 1) {
        // Read before the marker and behind it: the host's knock-down, if it sent one, is ahead of the marker.
        const int before = Down();
        if (!TU::AwaitMark(DM::Tag::kGhostCar, mark)) return "INVALID the host's marker never came";
        const int behind = Down();
        if (behind < 0) return "INVALID the guest's ragdoll state could not be read";
        return before == 1 || behind == 1 ? "ok 1" : "ok 0";
    }
    if (std::sscanf(command.c_str(), "cars %u %u", &mark, &eid) == 2) {
        if (!TU::AwaitMark(DM::Tag::kGhostCar, mark)) return "INVALID the host's marker never came";
        // A spawn that waits for its class is still on its way.
        if (!TU::Poll("the car's class", 30, [&] {
                void* one = nullptr;
                return Count(kCarClass, one) > 0 || !coop::element::class_load_wait::IsParked("PropSpawn", eid);
            }))
            return "INVALID the car's class never loaded on the guest";
        TU::OnGT([] { ue_wrap::object_index::DrainAll(); });
        return TU::Text("ok %d", Cars());
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

bool Fallen() {
    coop::RemotePlayer* const guest = PL::Registry::Get().Puppet(1);
    return guest && guest->IsRagdollDisplayed();
}

// Where a body let down over `reckoned` comes to stand on the road: its centre. The road is no part of the navigation mesh, so
// what holds a player up is asked instead. False with `why`. Game thread.
bool RoadStand(void* puppet, const FVector& reckoned, FVector& out, const char*& why) {
    const float half = E::GetActorCharacterHalfHeight(puppet), radius = E::GetActorCharacterRadius(puppet);
    if (!(half > 0.f) || !(radius > 0.f)) return why = "the guest's capsule could not be read", false;
    const FVector from{reckoned.X, reckoned.Y, reckoned.Z + half + kLevelCm};
    void* const ignore[1] = {puppet};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::CapsuleDrop(puppet, from, radius, half, 2.f * kLevelCm, ignore, 1, &hit))
        return why = "the road could not be traced", false;
    if (hit.startInside) return why = "something solid stands over the road there", false;
    if (!hit.blocked) return why = "no road within 1.5 m of the reckoned height", false;
    out = {from.X, from.Y, from.Z - hit.distance};
    return true;
}

// The guest stood on the road below the box, before the car comes. No walk leads there, so it is sent by the game's own
// teleport, and is there once its own body and the host's puppet of it are.
bool StandGuest() {
    FVector to{};
    bool sent = false;
    const char* why = "the host's world has no ghost car box, or no guest stands in it";
    TU::OnGT([&] {
        void* box = nullptr;
        void* const puppet = DS::Puppet();
        FVector at{};
        if (!puppet || Count(kBoxClass, box) == 0 || !E::TryGetActorLocation(box, at)) return;
        if (!RoadStand(puppet, {at.X, at.Y - kDownCm, at.Z - kDownCm * kSlope}, to, why)) return;
        sent = coop::teleport_client::OrderToPose(harness::session_runtime::Session(), 1, to, {});
        why = "the order was not sent";
    });
    if (!sent) return TU::Invalid("the guest cannot be stood on the road below the box: %hs", why), false;
    if (!TU::Asked(TU::Text("at %.2f %.2f %.2f", to.X, to.Y, to.Z), 60)) return false;
    if (!TU::Poll("the guest's puppet on the road", 30, [&] {
            FVector at{};
            void* const puppet = DS::Puppet();
            return puppet && E::TryGetActorLocation(puppet, at) && std::hypot(at.X - to.X, at.Y - to.Y, at.Z - to.Z) < kThereCm;
        }))
        return TU::Invalid("the host never saw the guest arrive on the road"), false;
    return true;
}

// The host's box is entered and its car drives down the road into the guest: whether it struck the guest's body on the host, and
// whether the guest fell. The car is left to its own drive for the first four seconds, then turned at a guest it missed; one
// that still misses has its own overlap handler run on the body, at speed. False when a verdict is said.
bool Drive(bool& fell, uint32_t& eid) {
    ue_wrap::CachedObjRef car;
    bool ran = false, down = false;
    uint32_t refused = 0;
    TU::OnGT([&] {
        down = Fallen();
        refused = coop::player_damage::RefusedDamage();
        coop::host_spawn_watcher::dev::ArmSpawnRecord(true);
        ran = !down && EnterBox();
    });
    // The world's list learns of a birth at the next frame's drain, and the car's own spawn goes out to the guest.
    const bool came = ran && TU::Poll("the host's car", 10, [&] {
        void* one = nullptr;
        if (Count(kCarClass, one) > 0) car.Set(one);
        const auto id = car.Get() ? coop::prop_element_tracker::GetPropElementIdForActor(car.Get()) : coop::element::kInvalidId;
        if (id == coop::element::kInvalidId || !coop::host_spawn_watcher::dev::SpawnSent(static_cast<uint32_t>(id))) return false;
        eid = static_cast<uint32_t>(id);
        return true;
    });
    TU::OnGT([] { coop::host_spawn_watcher::dev::ArmSpawnRecord(false); });
    if (down) return TU::Invalid("the guest was down before the car came"), false;
    if (!ran) return TU::Invalid("the host's box did not run"), false;
    if (!came) return TU::Invalid("the host's box made no car, or the car was never sent"), false;
    int polls = 0;
    const char* how = "by its own drive";
    bool struck = TU::Poll("the car to strike the guest's body", 14, [&] {
        void* const puppet = DS::Puppet();
        FVector at{}, from{};
        if (coop::player_damage::RefusedDamage() != refused) return true;
        if (!puppet || !car.Get() || !E::TryGetActorLocation(puppet, at) || !E::TryGetActorLocation(car.Get(), from)) return false;
        const float dx = at.X - from.X, dy = at.Y - from.Y;
        const float flat = std::hypot(dx, dy);
        const FVector v = E::GetActorVelocity(car.Get());
        if (polls++ % 3 == 0)
            UE_LOGI("ghost-car: STATE car (%.0f, %.0f, %.0f) at %.0f cm/s, %.0f cm from the guest's body, %.0f above it", from.X,
                    from.Y, from.Z, std::hypot(v.X, v.Y, v.Z), flat, from.Z - at.Z);
        if (polls > 40 && flat > 1.f) {
            how = "turned at them";
            E::SetComponentLinearVelocity(ue_wrap::prop::GetStaticMesh(car.Get()), dx / flat * kSpeed, dy / flat * kSpeed, v.Z);
        }
        return false;
    });
    if (!struck) {
        how = "by its handler alone";
        TU::OnGT([&] {
            void* const puppet = DS::Puppet();
            ue_wrap::ParamFrame f(car.Get() ? R::FindFunction(R::ClassOf(car.Get()), kCarTouches) : nullptr);
            if (!puppet || !f.valid() || !f.Set<void*>(L"OtherActor", puppet)) return;
            E::SetComponentLinearVelocity(ue_wrap::prop::GetStaticMesh(car.Get()), kSpeed, 0.f, 0.f);
            struck = ue_wrap::Call(car.Get(), f) && coop::player_damage::RefusedDamage() != refused;
        });
    }
    if (!struck) return TU::Invalid("the car never struck the guest's body on the host"), false;
    const uint32_t mark = TU::Mark(DM::Tag::kGhostCar);  // behind the knock-down, which the strike itself sent
    std::string said;
    if (!mark || TU::Ask(TU::Text("fell %u", mark), 150, said) != TU::Answer::Ok) return false;
    fell = said == "1";
    UE_LOGI("ghost-car: the host's car struck the guest (%hs), who %hs", how, fell ? "fell" : "kept standing");
    return true;
}

// One car on every machine: the guest's own box made none.
bool OneCar(uint32_t eid) {
    const uint32_t mark = TU::Mark(DM::Tag::kGhostCar);
    std::string cars;
    if (!mark || TU::Ask(TU::Text("cars %u %u", mark, eid), 150, cars) != TU::Answer::Ok) return false;
    const int here = Cars();
    UE_LOGI("ghost-car: %d car(s) on the host; the guest counted: %hs", here, cars.c_str());
    if (cars != "1") return TU::Fail("the guest does not have the host's one ghost car alone (it counted: %s)", cars.c_str()), false;
    if (here != 1) return TU::Fail("the host has %d ghost cars", here), false;
    return true;
}

void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("box");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (Cars() != 0) return TU::Invalid("the world already has a ghost car");
    bool fell = false;
    uint32_t eid = 0;
    if (!TU::Asked("box", 30) || !StandGuest() || !Drive(fell, eid) || !OneCar(eid)) return;
    TU::StepPassed();
    TU::StepIs("hit");
    if (!fell) return TU::Fail("the host's car struck the guest and the guest did not fall");
    TU::StepPassed();
    TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    if (coop::config::ResolveEnum(coop::config_registry::rows::ghost_car_drill) == "off") return 0;
    TU::Open("ghost-car", "ghostcar");
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else
        Play();
    return 0;
}

}  // namespace coop::dev::ghost_car_drill
