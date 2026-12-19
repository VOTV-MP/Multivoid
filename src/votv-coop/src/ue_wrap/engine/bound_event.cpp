// ue_wrap/engine/bound_event.cpp -- see ue_wrap/engine/bound_event.h.

#include "ue_wrap/engine/bound_event.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <string>

namespace ue_wrap::engine {

namespace R = ue_wrap::reflection;

bool CallBoundEvent(void* obj, const wchar_t* fname) {
    if (!obj || !fname || !R::IsLive(obj)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(obj), fname);
    if (!fn || R::FunctionFrameSize(fn) != 0) return false;
    return R::CallFunction(obj, fn, nullptr);
}

BoundEventStub FindBoundEventStub(void* owner, const wchar_t* prefix, const wchar_t* needle) {
    BoundEventStub out;
    if (!owner || !prefix || !needle || !R::IsLive(owner)) return out;
    void* const cls = R::ClassOf(owner);
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || R::OuterOf(o) != cls || !R::IsLiveByIndex(o, i)) continue;
        const std::wstring name = R::ToString(R::NameOf(o));
        if (name.rfind(L"BndEvt__", 0) != 0) continue;
        ++out.declared;
        if (name.rfind(prefix, 0) != 0 || name.find(needle) == std::wstring::npos) continue;
        ++out.matches;
        out.name = name;
    }
    return out;
}

}  // namespace ue_wrap::engine
