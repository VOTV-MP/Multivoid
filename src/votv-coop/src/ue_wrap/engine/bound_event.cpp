// ue_wrap/engine/bound_event.cpp -- see ue_wrap/engine/bound_event.h.

#include "ue_wrap/engine/bound_event.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/walk_census.h"

#include <intrin.h>

#include <string>
#include <utility>
#include <vector>

namespace ue_wrap::engine {

namespace R = ue_wrap::reflection;

bool CallBoundEvent(void* obj, const wchar_t* fname) {
    if (!obj || !fname || !R::IsLive(obj)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(obj), fname);
    if (!fn || R::FunctionFrameSize(fn) != 0) return false;
    return R::CallFunction(obj, fn, nullptr);
}

namespace {

// A class's stubs are fixed for the class's life, so each answer is kept with the class it was read from, a failed one too:
// the walk below covers the whole object array. Game thread only.
struct StubMemo {
    CachedObjRef    cls;
    std::wstring    prefix;
    std::wstring    needle;
    BoundEventStub  answer;
};
std::vector<StubMemo> g_stubMemo;

}  // namespace

BoundEventStub FindBoundEventStub(void* owner, const wchar_t* prefix, const wchar_t* needle) {
    BoundEventStub out;
    if (!owner || !prefix || !needle || !R::IsLive(owner)) return out;
    void* const cls = R::ClassOf(owner);
    for (auto it = g_stubMemo.begin(); it != g_stubMemo.end();) {
        if (!it->cls.Alive()) { it = g_stubMemo.erase(it); continue; }
        if (it->cls.Raw() == cls && it->prefix == prefix && it->needle == needle) return it->answer;
        ++it;
    }
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || R::OuterOf(o) != cls || (R::SlotFlags(i) & R::slot_flags::Dying)) continue;
        const std::wstring name = R::ToString(R::NameOf(o));
        if (name.rfind(L"BndEvt__", 0) != 0) continue;
        ++out.declared;
        if (name.rfind(prefix, 0) != 0 || name.find(needle) == std::wstring::npos) continue;
        ++out.matches;
        out.name = name;
    }
    StubMemo memo;
    memo.cls.Set(cls);
    memo.prefix = prefix;
    memo.needle = needle;
    memo.answer = out;
    g_stubMemo.push_back(std::move(memo));
    return out;
}

}  // namespace ue_wrap::engine
