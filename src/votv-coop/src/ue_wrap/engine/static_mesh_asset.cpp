// ue_wrap/engine/static_mesh_asset.cpp -- see ue_wrap/engine/static_mesh_asset.h.

#include "ue_wrap/engine/static_mesh_asset.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstdint>

namespace ue_wrap::static_mesh_asset {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

void* AssetOf(void* component) {
    if (!component || !R::IsLive(component)) return nullptr;
    static R::InstanceOffset s_mesh{L"StaticMesh"};
    const int32_t off = s_mesh.Of(component);
    void* mesh = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(component) + off) : nullptr;
    return mesh && R::IsLive(mesh) ? mesh : nullptr;
}

}  // namespace

std::wstring SurfaceName(void* component) {
    void* mesh = AssetOf(component);
    if (!mesh) return {};
    void* getMaterial = R::FindDispatchFunctionCached(R::ClassOf(mesh), L"GetMaterial");
    ParamFrame slot(getMaterial);
    if (!slot.valid() || !slot.Set<int32_t>(L"MaterialIndex", 0) || !ue_wrap::Call(mesh, slot)) return {};
    void* material = slot.Get<void*>(L"ReturnValue");
    if (!material || !R::IsLive(material)) return {};
    void* getSurface = R::FindDispatchFunctionCached(R::ClassOf(material), L"GetPhysicalMaterial");
    ParamFrame surface(getSurface);
    if (!surface.valid() || !ue_wrap::Call(material, surface)) return {};
    void* physical = surface.Get<void*>(L"ReturnValue");
    return physical && R::IsLive(physical) ? R::ToString(R::NameOf(physical)) : std::wstring();
}

bool ConvexVolume(void* component, float& cm3) {
    void* mesh = AssetOf(component);
    if (!mesh) return false;
    // Latched: the library's default object and its function are each a walk of the object array by name.
    static CachedObjRef s_lib;
    static void* s_fn = nullptr;
    if (!s_lib.Alive()) {
        s_lib.Set(R::FindClassDefaultObject(L"bpCodeLib"));
        s_fn = nullptr;
    }
    void* lib = s_lib.Get();
    if (lib && !s_fn) s_fn = R::FindFunction(R::ClassOf(lib), L"meshConvexVolume2");
    void* fn = lib ? s_fn : nullptr;
    if (!fn) return false;
    // A native of the game's own library: its two parameters are found by shape (the mesh in, the volume out).
    std::wstring in, out;
    for (const auto& p : R::FunctionParams(fn)) {
        if (p.flags & P::cpf::ReturnParm) continue;
        if ((p.flags & P::cpf::OutParm) && p.size == static_cast<int32_t>(sizeof(float))) out = p.name;
        else if (p.size == static_cast<int32_t>(sizeof(void*))) in = p.name;
    }
    ParamFrame f(fn);
    if (in.empty() || out.empty() || !f.valid() || !f.Set<void*>(in.c_str(), mesh) || !ue_wrap::Call(lib, f)) return false;
    cm3 = f.Get<float>(out.c_str());
    return true;
}

}  // namespace ue_wrap::static_mesh_asset
