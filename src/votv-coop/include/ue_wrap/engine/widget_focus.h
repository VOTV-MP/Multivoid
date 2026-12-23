// ue_wrap/engine/widget_focus.h -- giving a widget the local player's user focus, and asking whether a widget holds the keyboard
// focus. One owner of the local controller a focus call needs, for every screen that focuses a widget. Engine-wrapper layer
// (principle 7): no gameplay, network or coop state. Game thread only.

#pragma once

namespace ue_wrap::umg {

// What TextFieldFocused saw, for a log line.
struct TextFocus {
    void* widget = nullptr;   // the field that counted, else the first one some user holds, else null
    bool  user0 = false;      // that field holds the local player's focus
    bool  anyUser = false;    // some user holds that field
    bool  ifaceAny = false;   // some user's focus is on the active interface or inside it
    int   asked = 0;          // how many fields were asked
};

// UWidget::SetUserFocus on `widget` for the local player's controller (GameplayStatics::GetPlayerController(0)). False, logged,
// when the widget is null, the function did not resolve, or there is no local controller; true means the call was made, not that
// the widget took the focus (a widget that is not focusable ignores it: ask HasKeyboardFocus).
bool SetUserFocus(void* widget);

// UWidget::HasKeyboardFocus, through the UFunction. False, with `out` untouched, when the widget is null or the function did not
// resolve: "no reading" is never mistaken for "no focus".
bool HasKeyboardFocus(void* widget, bool& out);

// Whether the local player's keyboard focus sits on `widget` itself or on anything inside it: HasKeyboardFocus, or
// HasUserFocusedDescendants for the local controller (the user-0 variant: the all-users HasFocusedDescendants stays true on a
// widget another virtual user focused). False, with `out` untouched, when either function or the controller did not resolve.
bool HoldsUserFocus(void* widget, bool& out);

// Whether `widget` is a live instance rather than a widget template.
bool IsLiveWidgetInstance(void* widget);

// Whether a text field takes the typing now: a live EditableText, EditableTextBox, MultiLineEditableText or
// MultiLineEditableTextBox that holds the local player's focus, or a field of `activeInterface` that any
// user holds. The second half is the in-world screens, typed into through a virtual user; only that screen's own fields
// count, because a virtual user's focus can stay on a field after its screen is left. `activeInterface` may be
// null. A lookup over every such field with several reflected calls each: for an event, never per tick.
bool TextFieldFocused(void* activeInterface, TextFocus* out = nullptr);

}  // namespace ue_wrap::umg
