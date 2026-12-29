// coop/dev/ghost_car_drill.cpp -- see coop/dev/ghost_car_drill.h.

#include "coop/dev/ghost_car_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::ghost_car_drill {
namespace {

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

std::string RunCommand(int, const std::string& command) {
    if (command == "box") {
        bool ran = false;
        TU::OnGT([&] { ran = EnterBox(); });
        return ran ? "ok" : "INVALID the guest's world has no ghost car box, or its handler did not run";
    }
    if (command == "cars") {
        if (!TU::Poll("a ghost car on the guest", 30, [] {
                void* one = nullptr;
                return Count(kCarClass, one) > 0;
            }))
            return "ok 0";
        ::Sleep(3000);   // a second car, if one is on its way
        return TU::Text("ok %d", Cars());
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

bool Fallen() {
    coop::RemotePlayer* const guest = PL::Registry::Get().Puppet(1);
    return guest && guest->IsRagdollDisplayed();
}

// The guest stood on the road below the box, before the car comes. The road is no part of the navigation mesh, so the place is
// reckoned from the box and judged by the guest's body staying there.
bool StandGuest() {
    FVector to{};
    bool sent = false;
    TU::OnGT([&] {
        void* box = nullptr;
        FVector at{};
        if (Count(kBoxClass, box) == 0 || !E::TryGetActorLocation(box, at)) return;
        to = {at.X, at.Y - kDownCm, at.Z - kDownCm * kSlope + 120.f};
        sent = coop::teleport_client::OrderToPose(harness::session_runtime::Session(), 1, to, {});
    });
    if (!sent) return TU::Invalid("the host's world has no ghost car box, or the guest could not be sent to it"), false;
    ::Sleep(4000);   // to land, or to fall through
    bool stands = false;
    TU::OnGT([&] {
        FVector at{};
        void* const puppet = DS::Puppet();
        if (!puppet || !E::TryGetActorLocation(puppet, at)) return;
        stands = std::hypot(at.X - to.X, at.Y - to.Y, at.Z - to.Z) < 250.f;
        UE_LOGI("ghost-car: the guest sent to (%.0f, %.0f, %.0f) is at (%.0f, %.0f, %.0f)", to.X, to.Y, to.Z, at.X, at.Y, at.Z);
    });
    if (!stands) TU::Invalid("the guest does not stand on the road below the box");
    return stands;
}

// The host's box is entered and its car drives down the road into the guest: whether it struck the guest's body on the host, and
// whether the guest fell. The car is left to its own drive for the first four seconds, then turned at a guest it missed; one
// that still misses has its own overlap handler run on the body, at speed. False when a verdict is said.
bool Drive(bool& fell) {
    ue_wrap::CachedObjRef car;
    bool ran = false, down = false;
    uint32_t refused = 0;
    TU::OnGT([&] {
        down = Fallen();
        refused = coop::player_damage::RefusedDamage();
        ran = !down && EnterBox();
    });
    if (down) return TU::Invalid("the guest was down before the car came"), false;
    if (!ran) return TU::Invalid("the host's box did not run"), false;
    // The world's list learns of a birth at the next frame's drain.
    if (!TU::Poll("the host's car", 5, [&] {
            void* one = nullptr;
            if (Count(kCarClass, one) > 0) car.Set(one);
            return car.Get() != nullptr;
        }))
        return TU::Invalid("the host's box made no car"), false;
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
    fell = TU::Poll("the guest to fall", 10, [] { return Fallen(); });
    UE_LOGI("ghost-car: the host's car struck the guest (%hs), who %hs", how, fell ? "fell" : "kept standing");
    return true;
}

// One car on every machine: the guest's own box made none.
bool OneCar() {
    std::string cars;
    if (TU::Ask("cars", 60, cars) != TU::Answer::Ok) return false;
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
    if (!TU::Asked("box", 30) || !StandGuest() || !Drive(fell) || !OneCar()) return;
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
