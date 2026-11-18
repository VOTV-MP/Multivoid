// ue_wrap/actors/custom_wall.cpp -- see ue_wrap/actors/custom_wall.h.

#include "ue_wrap/actors/custom_wall.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::custom_wall {
namespace {

namespace R = reflection;

R::InstanceOffset g_health{L"health"};
R::InstanceOffset g_mesh{L"mesh"};

}  // namespace

bool ReadHealth(void* wall, float& out) {
    if (!wall || !R::IsLive(wall)) return false;
    const int32_t off = g_health.Of(wall);
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(wall) + off, sizeof(out));
    return true;
}

bool SetCrack(void* wall, float value) {
    if (!wall || !R::IsLive(wall)) return false;
    const int32_t off = g_mesh.Of(wall);
    if (off < 0) return false;
    void* mesh = nullptr;
    std::memcpy(&mesh, static_cast<const uint8_t*>(wall) + off, sizeof(mesh));
    if (!mesh || !R::IsLive(mesh)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(mesh), L"SetScalarParameterValueOnMaterials");
    ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    const R::FName name = fname_utils::StringToFName(L"crack");
    if (!f.SetRaw(L"ParameterName", &name, sizeof(name)) || !f.Set<float>(L"ParameterValue", value)) return false;
    return Call(mesh, f);
}

}  // namespace ue_wrap::custom_wall
