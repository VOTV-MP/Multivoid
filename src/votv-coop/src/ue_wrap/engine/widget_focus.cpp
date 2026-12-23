// ue_wrap/engine/widget_focus.cpp -- see ue_wrap/engine/widget_focus.h.

#include "ue_wrap/engine/widget_focus.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <vector>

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

// UWidget::HasUserFocusedDescendants for `pc`. False, with `out` untouched, when it did not resolve or `pc` is null.
bool DescendantsHoldUserFocus(void* widget, void* pc, bool& out) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), L"HasUserFocusedDescendants");
    if (!fn || !pc) return false;
    ParamFrame frame(fn);
    if (!frame.Set<void*>(L"PlayerController", pc) || !Call(widget, frame)) return false;
    out = frame.Get<bool>(L"ReturnValue");
    return true;
}

// A bool UFunction of UWidget that takes nothing; false when it did not resolve.
bool Ask(void* widget, const wchar_t* name) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), name);
    if (!fn) return false;
    ParamFrame frame(fn);
    return Call(widget, frame) && frame.Get<bool>(L"ReturnValue");
}

// Whether any user, a virtual one too, holds focus on `widget` or inside it.
bool AnyUserHolds(void* widget) { return Ask(widget, L"HasAnyUserFocus") || Ask(widget, L"HasFocusedDescendants"); }

// Whether `widget` is part of `screen`: a widget's outer is its tree, a tree's the user widget that owns it.
bool IsPartOf(void* widget, void* screen) {
    void* outer = R::OuterOf(widget);
    for (int d = 0; outer && d < 16; ++d) {
        if (outer == screen) return true;
        outer = R::OuterOf(outer);
    }
    return false;
}

// Every instance of the four native text field classes and of their subclasses, templates included.
void CollectTextFields(std::vector<void*>& out) {
    static const wchar_t* const kClasses[] = {L"EditableText", L"EditableTextBox", L"MultiLineEditableText",
                                              L"MultiLineEditableTextBox"};
    for (const wchar_t* name : kClasses) {
        void* const cls = object_index::ClassByName(name);
        if (!cls) continue;
        object_index::ForEachInstanceOfKind(
            cls, [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &out);
    }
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
    return DescendantsHoldUserFocus(widget, LocalController(widget), out);
}

// Every WidgetBlueprintGeneratedClass stores a template tree, and templates dominate the widget population; the
// Default__ name does not catch them, since a template's immediate Outer is a UWidgetTree like a live instance's. The
// discriminator is further up: a template's chain reaches its generated class, a live widget's a UUserWidget or the
// World. The cached class is pointer-compared; ClassNameOf allocates.
bool IsLiveWidgetInstance(void* widget) {
    static void* s_generated = nullptr;   // a native class, kept once found
    if (!s_generated) s_generated = R::FindClass(L"WidgetBlueprintGeneratedClass");
    void* outer = R::OuterOf(widget);
    for (int d = 0; outer && d < 8; ++d) {
        if (R::NameStartsWith(R::NameOf(outer), L"Default__")) return false;
        if (s_generated && R::ClassOf(outer) == s_generated) return false;
        outer = R::OuterOf(outer);
    }
    return true;
}

bool TextFieldFocused(void* activeInterface, TextFocus* out) {
    TextFocus seen;
    seen.ifaceAny = activeInterface && AnyUserHolds(activeInterface);
    std::vector<void*> fields;
    CollectTextFields(fields);
    void* pc = nullptr;
    bool found = false;
    for (void* const field : fields) {
        if (!R::IsLive(field) || R::NameStartsWith(R::NameOf(field), L"Default__") || !IsLiveWidgetInstance(field)) continue;
        ++seen.asked;
        if (!pc) pc = LocalController(field);
        bool user0 = false;
        if (HasKeyboardFocus(field, user0) && !user0) DescendantsHoldUserFocus(field, pc, user0);
        // Another user's focus counts only on a field of the active interface: the game leaves it on a field of a screen the
        // player has left. Elsewhere it is asked for the log alone.
        bool any = false;
        const bool counts = seen.ifaceAny && IsPartOf(field, activeInterface);
        if (!user0 && (counts || (out && !seen.widget))) any = AnyUserHolds(field);
        found = user0 || (any && counts);
        if (found || any) {
            seen.widget = field;
            seen.user0 = user0;
            seen.anyUser = user0 ? out && AnyUserHolds(field) : any;
        }
        if (found) break;
    }
    if (out) *out = seen;
    return found;
}

}  // namespace ue_wrap::umg
