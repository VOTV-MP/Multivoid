// coop/dev/prop_act_port_drill_critter.cpp -- the critters' arms of the ported families' drill (coop/dev/prop_act_port_drill):
// their verbs, a pickaxe's hits on the crystals and a vein, and the critter's part of the join arm. See coop/props/prop_act_critter.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

#include <string>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr uint8_t kCritter = static_cast<uint8_t>(coop::net::PropActFamily::Critter);
constexpr Press kAct = Press::Action;

void Taken(void* argm) { SeedState(argm, 1, 0); }   // the argm is taken

// A pickaxe's hit on `copy` as the game's swing deals it: its damageByPlayer with this machine's own player, on its own place.
bool Strike(void* copy, uint32_t) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!copy || !me || !E::TryGetActorLocation(copy, at)) return false;
    at.Z += 50.f;   // the ore is born where the hit strikes
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(copy), L"damageByPlayer"));
    return f.valid() && f.Set<void*>(L"player", me) && ue_wrap::hit_result::Write(f, L"hit", copy, E::RootComponentOf(copy), at) &&
           f.Set<float>(L"damage", 10.f) && ue_wrap::Call(copy, f);
}

void SetInt(void* prop, const wchar_t* field, int32_t v) {
    const int32_t off = prop ? R::FindPropertyOffset(R::ClassOf(prop), field) : -1;
    if (off < 0) return Finish(coop::rig_verdict::Outcome::Invalid, "the prop has no %ls", field);
    *reinterpret_cast<int32_t*>(static_cast<char*>(prop) + off) = v;
}
// One hit short of dropping an ore, and more than one ore left, so the prop stands after it.
void CrystalReady(void* c) { SetInt(c, L"hits", 4); SeedState(c, 3, 0); }
void VeinReady(void* v) {
    uint8_t coals = 0;
    int32_t scale = 0;
    if (!ReadState(v, coals, scale)) return Finish(coop::rig_verdict::Outcome::Invalid, "the vein's state does not read");
    SetInt(v, L"hits", 1);
    SeedState(v, 5, scale);
}

// The ores of the three: the rows the crystal's `drop` and the vein's `spawnResource` name, and the quartz's.
std::wstring OreRow(const wchar_t* cls, const wchar_t* field) {
    void* const cdo = R::FindClassDefaultObject(cls);
    const int32_t off = cdo ? R::FindPropertyOffset(R::ClassOf(cdo), field) : -1;
    return off < 0 ? std::wstring() : R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(cdo) + off));
}
int32_t OreCount() {
    struct Ctx { std::wstring a, b; int32_t n; } ctx{OreRow(L"prop_radCrystal_C", L"drop"), OreRow(L"prop_coalVein_C", L"spawnResource"), 0};
    if (void* const base = ue_wrap::object_index::ClassByName(L"prop_C"))
        ue_wrap::object_index::ForEachInstanceOfKind(
            base, [](void* p, void* o, int32_t) {
                Ctx& x = *static_cast<Ctx*>(p);
                if (!R::IsLive(o)) return;
                const std::wstring row = ue_wrap::prop::GetPropNameString(o);
                if (!row.empty() && row != L"None" && (row == x.a || row == x.b || row == L"quartzcrystal")) ++x.n;
            }, &ctx);
    return ctx.n;
}

const Step kMine[] = {
    {.what = "crystal mined", .cls = L"prop_radCrystal_C", .family = kCritter, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = L"pickaxe", .holdCls = L"prop_pickaxe_C", .state = true, .custom = &Strike, .seed = &CrystalReady,
     .leftCount = &OreCount},
    {.what = "quartz mined", .cls = L"prop_radCrystal_quartz_C", .family = kCritter, .commit = false, .press = Press::Custom,
     .action = 0, .fn = nullptr, .hold = L"pickaxe", .holdCls = L"prop_pickaxe_C", .state = true, .custom = &Strike,
     .seed = &CrystalReady, .leftCount = &OreCount},
    {.what = "coal vein mined", .cls = L"prop_coalVein_C", .family = kCritter, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = L"pickaxe", .holdCls = L"prop_pickaxe_C", .state = true, .custom = &Strike, .seed = &VeinReady,
     .leftCount = &OreCount},
};

const Step kVerbs[] = {
    {"duck quack", L"prop_duc_C", kCritter, false, kAct, 4, nullptr, nullptr, nullptr, true},
    {"argm take", L"prop_argm_C", kCritter, false, kAct, 4, nullptr, nullptr, nullptr, true},
};
const Step kJoin[] = {
    {"argm", L"prop_argm_C", kCritter, false, kAct, 0, nullptr, nullptr, nullptr, true, nullptr, &Taken},
    {"coal vein's roll", L"prop_coalVein_C", kCritter, false, kAct, 0, nullptr, nullptr, nullptr, true},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("critter", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("mine", Kind::Verbs, kMine)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
