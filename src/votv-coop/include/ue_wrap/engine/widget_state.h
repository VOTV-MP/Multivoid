// ue_wrap/engine/widget_state.h -- what the engine reads of a widget's live state: enabled, hovered, visible, and a button's
// pressed. The reads of the widgets' own UFunctions, through ProcessEvent; the writes and the building of widgets are umg_build. Game thread
// only.

#pragma once

#include <cstdint>
#include <optional>

namespace ue_wrap::umg {

// UWidget::GetIsEnabled, through the UFunction. GAME THREAD. nullopt when the widget is null, the function
// unresolved or the dispatch refused (said once), so "no reading" is never mistaken for "disabled". (The visibility
// read is WidgetVisibility, below.)
std::optional<bool> WidgetIsEnabled(void* widget);

// UWidget::IsHovered, through the UFunction: whether Slate reads the widget as under the pointer. GAME THREAD. False
// when the widget is null, the function unresolved or the dispatch refused (said once), with `out` untouched.
bool WidgetIsHovered(void* widget, bool& out);

// UWidget::HasMouseCapture, through the UFunction: whether the widget holds the mouse, as a pressed button does until its
// release. GAME THREAD. False when the widget is null, the function unresolved or the dispatch refused (said once), with `out`
// untouched.
bool WidgetHasMouseCapture(void* widget, bool& out);

// UButton::IsPressed, through the UFunction: whether Slate's button has taken a press and not yet seen it released. GAME
// THREAD. False, with `out` untouched, when the widget is null or is not a UButton, the function is unresolved or the
// dispatch refused (said once): "no reading" is never mistaken for "not pressed".
bool ButtonIsPressed(void* widget, bool& out);

// The widget's own live ESlateVisibility (UWidget::GetVisibility, read from the built SWidget): Visible 0,
// Collapsed 1, Hidden 2, HitTestInvisible 3, SelfHitTestInvisible 4. nullopt when the read failed. Not
// the effective visibility: a collapsed parent leaves the child's own value as it was.
std::optional<uint8_t> WidgetVisibility(void* widget);

// UWidget::GetParent, through the UFunction: the panel that holds the widget; null for a root, a widget that is not placed, or a
// read that failed. UWidget declares no Parent property, so a reflected field read of that name answers null for every widget.
// GAME THREAD.
void* WidgetParent(void* widget);

}  // namespace ue_wrap::umg
