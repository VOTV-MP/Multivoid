// ue_wrap/engine/widget_focus.cpp -- see ue_wrap/engine/widget_focus.h.

#include "ue_wrap/engine/widget_focus.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace ue_wrap::umg {
namespace {

namespace R = reflection;

// GameplayStatics::GetPlayerController(0): the local controller, which exists at the menu. `worldFallback` names the world when
// the engine has none of its own to give.
void* LocalController(void* worldFallback) {
    void* cdo = R::FindClassDefaultObject(L"GameplayStatics");
    void* cls = cdo ? R::ClassOf(cdo) : nullptr;
    void* fn  = cls ? R::FindFunction(cls, L"GetPlayerController") : nullptr;
    if (!fn) return nullptr;
    void* ctx = engine::GetWorldContext();
    if (!ctx) ctx = worldFallback;
    ParamFrame frame(fn);
    if (!frame.Set<void*>(L"WorldContextObject", ctx) || !frame.Set<int32_t>(L"PlayerIndex", 0)) return nullptr;
    return Call(cdo, frame) ? frame.Get<void*>(L"ReturnValue") : nullptr;
}

}  // namespace

bool SetUserFocus(void* widget) {
    if (!widget) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), L"SetUserFocus");
    void* pc = LocalController(widget);
    if (!fn || !pc) {
        UE_LOGE("widget_focus: SetUserFocus=%d controller=%d -- the widget is not focused", fn ? 1 : 0, pc ? 1 : 0);
        return false;
    }
    ParamFrame frame(fn);
    return frame.Set<void*>(L"PlayerController", pc) && Call(widget, frame);
}

bool HasKeyboardFocus(void* widget, bool& out) {
    if (!widget) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), L"HasKeyboardFocus");
    if (!fn) return false;
    ParamFrame frame(fn);
    if (!Call(widget, frame)) return false;
    out = frame.Get<bool>(L"ReturnValue");
    return true;
}

bool HoldsUserFocus(void* widget, bool& out) {
    bool self = false;
    if (!HasKeyboardFocus(widget, self)) return false;
    if (self) { out = true; return true; }
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), L"HasUserFocusedDescendants");
    void* pc = LocalController(widget);
    if (!fn || !pc) return false;
    ParamFrame frame(fn);
    if (!frame.Set<void*>(L"PlayerController", pc) || !Call(widget, frame)) return false;
    out = frame.Get<bool>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::umg
