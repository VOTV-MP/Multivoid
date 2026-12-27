// coop/dev/kerfur_serve_drill_task.cpp -- see coop/dev/kerfur_serve_drill_task.h.

#include "coop/dev/kerfur_serve_drill_task.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/daily_task.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <vector>

namespace coop::dev::kerfur_serve_drill::disc {
namespace {

namespace DNC = ue_wrap::daynightcycle;
namespace DSH = ue_wrap::dish;
namespace DT  = ue_wrap::daily_task;
namespace R   = ue_wrap::reflection;

// The task struct goes whole from the maker's out parameter into the setter's parameter, as the day roll passes it
// on. Its size is the span up to the parameter after it in the setter's frame.
const char* MakeAndSet() {
    void* const cycle = DNC::Cycle();
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* gm = ue_wrap::world_singleton::Gamemode();
    if (!cycle || !lib || !gm) return "the day's cycle, lib_C or the gamemode did not read";
    ue_wrap::ParamFrame make(R::FindFunction(R::ClassOf(cycle), L"createNewTask"));
    ue_wrap::ParamFrame set(R::FindFunction(R::ClassOf(lib), L"setTaskNew"));
    if (!make.valid() || !set.valid()) return "createNewTask or setTaskNew did not resolve";
    const int32_t at = set.ParamOffset(L"taskInfo");
    const int32_t next = set.ParamOffset(L"__WorldContext");
    if (at < 0 || next <= at) return "setTaskNew's parameters did not read";
    std::vector<uint8_t> task(static_cast<size_t>(next - at), 0u);
    if (!ue_wrap::Call(cycle, make) || !make.GetRaw(L"struct_taskNew", task.data(), next - at))
        return "createNewTask did not run";
    if (!set.SetRaw(L"taskInfo", task.data(), next - at) || !set.SetRaw(L"__WorldContext", &gm, sizeof(gm)) ||
        !ue_wrap::Call(lib, set))
        return "setTaskNew did not run";
    return nullptr;
}

}  // namespace

const char* GiveTaskOfDay() {
    if (const char* bad = MakeAndSet()) return bad;
    DT::View now{};
    if (!DSH::EnsureResolved() || !DT::Read(now)) return "the task or the dishes did not read back";
    const int32_t dishes = DSH::Count();
    int32_t onMap = 0;
    for (int32_t i = 0; i < now.requiredDishesNum; ++i)
        if (now.requiredDishes[i] >= 0 && now.requiredDishes[i] < dishes) ++onMap;
    UE_LOGI("[KERFUR-SERVE] host: today's task is set -- %d required dish(es), %d of them among the map's %d",
            now.requiredDishesNum, onMap, dishes);
    return onMap > 0 ? nullptr : "today's task requires no dish of the map, so the Omega would find none to go to";
}

}  // namespace coop::dev::kerfur_serve_drill::disc
