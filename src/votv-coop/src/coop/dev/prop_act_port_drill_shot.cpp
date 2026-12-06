// coop/dev/prop_act_port_drill_shot.cpp -- the Shot family's arm of the ported families' drill (coop/dev/prop_act_port_drill): a
// cookinator's shot of a raw steak, judged at the host's run. See coop/props/prop_act_shot.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;
constexpr uint8_t kShot = static_cast<uint8_t>(coop::net::PropActFamily::Shot);

void* g_cookinator = nullptr;   // the asker's own, spawned at its first shot

// A cookinator of the asker's own, fired with its hit on the prop, as its shot's trace ends there.
bool Fire(void* target, uint32_t) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{}, t{};
    if (!target || !me || !E::TryGetActorLocation(me, at) || !E::TryGetActorLocation(target, t)) return false;
    if (!g_cookinator || !R::IsLive(g_cookinator)) {
        const auto r = CR::ResolveClass(L"prop_cookinator_C", CR::AnyFamily(), CR::Load::Immediate);
        const bool found = r.state == CR::ClassState::Found && r.cls;
        g_cookinator = found ? E::SpawnActor(r.cls, ue_wrap::FVector{at.X, at.Y, at.Z + 200.f}) : nullptr;
    }
    ue_wrap::ParamFrame f(g_cookinator ? R::FindDispatchFunctionCached(R::ClassOf(g_cookinator), L"fired") : nullptr);
    return f.valid() && ue_wrap::hit_result::Write(f, L"hit", target, E::RootComponentOf(target), t) && ue_wrap::Call(g_cookinator, f);
}

const Step kVerbs[] = {
    {"cookinator shot", L"prop_cookingFood_rawSteak_C", kShot, false, Press::Custom, 0, nullptr, nullptr, nullptr, false, &Fire},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("shot", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
