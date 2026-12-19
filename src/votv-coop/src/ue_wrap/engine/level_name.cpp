// ue_wrap/engine/level_name.cpp -- see ue_wrap/engine/level_name.h.

#include "ue_wrap/engine/level_name.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"

namespace ue_wrap::engine {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

std::wstring CurrentLevelName() {
    void* const ctx = GetWorldContext();
    void* const cdo = ctx ? R::FindClassDefaultObject(P::name::GameplayStaticsClass) : nullptr;
    void* const fn = cdo ? R::FindFunction(R::ClassOf(cdo), L"GetCurrentLevelName") : nullptr;
    if (!fn) return std::wstring();
    ParamFrame f(fn);
    if (!f.valid()) return std::wstring();
    f.Set<void*>(L"WorldContextObject", ctx);
    f.Set<bool>(L"bRemovePrefixString", true);
    if (!Call(cdo, f)) return std::wstring();
    const int32_t off = f.ParamOffset(L"ReturnValue");
    // The returned FString's buffer is the engine's own and is left to it, as every FString a reflected call hands back is
    // (fstring_utils.h): one small string per ask.
    return off >= 0 ? field_io::ReadFStringAt(f.data(), off) : std::wstring();
}

}  // namespace ue_wrap::engine
