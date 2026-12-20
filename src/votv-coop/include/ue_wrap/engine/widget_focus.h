// ue_wrap/engine/widget_focus.h -- giving a widget the local player's user focus, and asking whether a widget holds the keyboard
// focus. One owner of the local controller a focus call needs, for every screen that focuses a widget. Engine-wrapper layer
// (principle 7): no gameplay, network or coop state. Game thread only.

#pragma once

namespace ue_wrap::umg {

// UWidget::SetUserFocus on `widget` for the local player's controller (GameplayStatics::GetPlayerController(0)). False, logged,
// when the widget is null, the function did not resolve, or there is no local controller; true means the call was made, not that
// the widget took the focus (a widget that is not focusable ignores it: ask HasKeyboardFocus).
bool SetUserFocus(void* widget);

// UWidget::HasKeyboardFocus, through the UFunction. False, with `out` untouched, when the widget is null or the function did not
// resolve: "no reading" is never mistaken for "no focus".
bool HasKeyboardFocus(void* widget, bool& out);

}  // namespace ue_wrap::umg
