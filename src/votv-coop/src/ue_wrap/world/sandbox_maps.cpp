// ue_wrap/world/sandbox_maps.cpp -- see ue_wrap/world/sandbox_maps.h.

#include "ue_wrap/world/sandbox_maps.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::sandbox_maps {
namespace {

namespace R = ue_wrap::reflection;

// A bound on what is read, not on what the game lists: the list is fourteen long.
constexpr int32_t kMaxMaps = 64;

}  // namespace

bool Read(std::vector<std::wstring>& out) {
    out.clear();
    void* const cdo = R::FindClassDefaultObject(L"lib_getFunc_C");
    void* const fn = cdo ? R::FindFunction(R::ClassOf(cdo), L"getSandboxMaps") : nullptr;
    if (!fn) {
        UE_LOGW("sandbox_maps: lib_getFunc_C::getSandboxMaps does not resolve (cdo=%p)", cdo);
        return false;
    }
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"__WorldContext", world_singleton::GameInstance());
    if (!Call(cdo, f)) {
        UE_LOGW("sandbox_maps: getSandboxMaps did not dispatch");
        return false;
    }
    struct RawArray { uint8_t* data; int32_t num; int32_t max; };
    const RawArray arr = f.Get<RawArray>(L"maps");
    if (!arr.data || arr.num <= 0) {
        if (arr.data) R::EngineFree(arr.data);   // an empty answer may still own a buffer
        UE_LOGW("sandbox_maps: getSandboxMaps answered no maps");
        return false;
    }
    for (int32_t i = 0; i < arr.num && i < kMaxMaps; ++i) {
        R::FName name{};
        std::memcpy(&name, arr.data + static_cast<size_t>(i) * sizeof(name), sizeof(name));
        out.push_back(R::ToString(name));
    }
    // The array was copied into the frame's out parameter by the function: the buffer is ours to give back to the engine.
    R::EngineFree(arr.data);
    return !out.empty();
}

}  // namespace ue_wrap::sandbox_maps
