// ue_wrap/engine/widget_values.cpp -- see ue_wrap/engine/widget_values.h.

#include "ue_wrap/engine/widget_values.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ue_wrap::umg {
namespace {

namespace P = profile;
namespace R = reflection;

// Resolved once per class and function pair, and a miss said once: classes and UFunctions never move within a process, so
// a null after a resolve is a recook problem.
struct FnCache {
    const wchar_t* cls;
    const wchar_t* fn;
    void*          ptr;
    bool           tried;
};

void* Resolve(FnCache& c) {
    if (c.ptr || c.tried) return c.ptr;
    c.tried = true;
    void* const k = R::FindClass(c.cls);
    c.ptr = k ? R::FindFunction(k, c.fn) : nullptr;
    if (!c.ptr)
        UE_LOGE("widget_values: %ls::%ls unresolved -- FindFunction matches the OWNING class only", c.cls, c.fn);
    return c.ptr;
}

FnCache g_renderScale {P::name::WidgetClass,       L"SetRenderScale",                nullptr, false};
FnCache g_percent     {L"ProgressBar",             L"SetPercent",                    nullptr, false};
FnCache g_fill        {L"ProgressBar",             L"SetFillColorAndOpacity",        nullptr, false};
FnCache g_position    {P::name::UserWidgetClass,   P::name::SetPositionInViewportFn, nullptr, false};
FnCache g_alignment   {P::name::UserWidgetClass,   P::name::SetAlignmentInViewportFn, nullptr, false};

}  // namespace

bool CallOneValue(void* obj, const wchar_t* cls, const wchar_t* fnName, const void* value, int32_t size) {
    void* const c = R::FindClass(cls);
    void* const fn = c ? R::FindFunction(c, fnName) : nullptr;
    if (!obj || !fn) return false;
    for (const R::ParamInfo& p : R::FunctionParams(fn)) {
        if (p.flags & P::cpf::ReturnParm) continue;
        if (p.size != size) return false;
        ParamFrame f(fn);
        return f.SetRaw(p.name.c_str(), value, size) && Call(obj, f);
    }
    return false;
}

bool SetRenderScale(void* widget, float scale) {
    void* const fn = Resolve(g_renderScale);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D both{scale, scale};
    return f.SetRaw(L"Scale", &both, sizeof(both)) && Call(widget, f);
}

bool SetProgressPercent(void* bar, float percent) {
    void* const fn = Resolve(g_percent);
    if (!bar || !fn) return false;
    ParamFrame f(fn);
    return f.Set<float>(L"InPercent", percent) && Call(bar, f);
}

bool SetProgressFillColor(void* bar, const FLinearColor& rgba) {
    void* const fn = Resolve(g_fill);
    if (!bar || !fn) return false;
    ParamFrame f(fn);
    return f.SetRaw(L"InColor", &rgba, sizeof(rgba)) && Call(bar, f);
}

bool SetPositionInViewport(void* userWidget, float x, float y) {
    void* const fn = Resolve(g_position);
    if (!userWidget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D at{x, y};
    f.SetRaw(L"Position", &at, sizeof(at));
    f.Set<bool>(L"bRemoveDPIScale", true);   // pixels from the projection, not DPI-scaled units
    return Call(userWidget, f);
}

bool SetAlignmentInViewport(void* userWidget, float x, float y) {
    void* const fn = Resolve(g_alignment);
    if (!userWidget || !fn) return false;
    ParamFrame f(fn);
    const FVector2D at{x, y};
    return f.SetRaw(L"Alignment", &at, sizeof(at)) && Call(userWidget, f);
}

}  // namespace ue_wrap::umg
