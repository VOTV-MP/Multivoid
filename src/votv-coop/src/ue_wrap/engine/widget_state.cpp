// ue_wrap/engine/widget_state.cpp -- see ue_wrap/engine/widget_state.h.

#include "ue_wrap/engine/widget_state.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ue_wrap::umg {
namespace {

namespace P = profile;
namespace R = reflection;

// Resolved once per class and function pair; a miss logs once and is not retried.
struct FnCache {
    const wchar_t* cls;
    const wchar_t* fn;
    void*          ptr;
    bool           tried;
};

void* Resolve(FnCache& c) {
    if (c.ptr || c.tried) return c.ptr;
    c.tried = true;
    void* k = R::FindClass(c.cls);
    if (!k) {
        UE_LOGE("umg: class '%ls' not found -- '%ls' is unavailable this session", c.cls, c.fn);
        return nullptr;
    }
    c.ptr = R::FindFunction(k, c.fn);
    if (!c.ptr)
        UE_LOGE("umg: %ls::%ls unresolved -- FindFunction matches the OWNING class only; is this the right owner "
                "after a recook?", c.cls, c.fn);
    return c.ptr;
}

FnCache g_getVis     {L"Widget",         L"GetVisibility",        nullptr, false};
FnCache g_getParent  {L"Widget",         L"GetParent",            nullptr, false};
FnCache g_getEnabled {P::name::WidgetClass, P::name::WidgetGetIsEnabledFn, nullptr, false};
FnCache g_getHovered {P::name::WidgetClass, P::name::WidgetIsHoveredFn, nullptr, false};
FnCache g_hasCapture {P::name::WidgetClass, P::name::WidgetHasMouseCaptureFn, nullptr, false};
FnCache g_isPressed  {P::name::ButtonClass, P::name::ButtonIsPressedFn, nullptr, false};

}  // namespace

std::optional<uint8_t> WidgetVisibility(void* widget) {
    void* fn = Resolve(g_getVis);
    if (!widget || !fn) return std::nullopt;
    ParamFrame f(fn);
    if (!Call(widget, f)) return std::nullopt;
    return f.Get<uint8_t>(L"ReturnValue");
}

void* WidgetParent(void* widget) {
    void* fn = Resolve(g_getParent);
    if (!widget || !fn) return nullptr;
    ParamFrame f(fn);
    return Call(widget, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

std::optional<bool> WidgetIsEnabled(void* widget) {
    void* fn = Resolve(g_getEnabled);
    if (!widget || !fn) return std::nullopt;
    ParamFrame f(fn);
    if (!Call(widget, f)) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGE("umg: WidgetIsEnabled (GetIsEnabled)'s dispatch was refused or faulted");
        }
        return std::nullopt;
    }
    return f.Get<bool>(L"ReturnValue");
}

bool WidgetIsHovered(void* widget, bool& out) {
    void* fn = Resolve(g_getHovered);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    if (!Call(widget, f)) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGE("umg: WidgetIsHovered (IsHovered)'s dispatch was refused or faulted");
        }
        return false;
    }
    out = f.Get<bool>(L"ReturnValue");
    return true;
}

bool WidgetHasMouseCapture(void* widget, bool& out) {
    void* fn = Resolve(g_hasCapture);
    if (!widget || !fn) return false;
    ParamFrame f(fn);
    if (!Call(widget, f)) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGE("umg: WidgetHasMouseCapture (HasMouseCapture)'s dispatch was refused or faulted");
        }
        return false;
    }
    out = f.Get<bool>(L"ReturnValue");
    return true;
}

bool ButtonIsPressed(void* widget, bool& out) {
    void* fn = Resolve(g_isPressed);
    void* button = R::FindClass(P::name::ButtonClass);
    if (!widget || !fn || !button) return false;
    // The UFunction belongs to UButton: a dispatch on any other class of widget would run it on the wrong layout.
    void* const bases[] = {button};
    if (!R::IsDescendantOfAny(R::ClassOf(widget), bases, 1)) return false;
    ParamFrame f(fn);
    if (!Call(widget, f)) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGE("umg: ButtonIsPressed (IsPressed)'s dispatch was refused or faulted");
        }
        return false;
    }
    out = f.Get<bool>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::umg
