// ue_wrap/engine/bound_event.cpp -- see ue_wrap/engine/bound_event.h.

#include "ue_wrap/engine/bound_event.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

namespace ue_wrap::engine {

namespace R = ue_wrap::reflection;

bool CallBoundEvent(void* obj, const wchar_t* fname) {
    if (!obj || !fname || !R::IsLive(obj)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(obj), fname);
    if (!fn || R::FunctionFrameSize(fn) != 0) return false;
    return R::CallFunction(obj, fn, nullptr);
}

}  // namespace ue_wrap::engine
