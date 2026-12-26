// ue_wrap/engine/widget_click.h -- a widget's delegate arrives as a call we catch, not a state we poll.
//
// A UButton's OnClicked, OnHovered, OnUnhovered, OnPressed and OnReleased, an EditableTextBox's OnTextChanged /
// OnTextCommitted, a USlider's OnValueChanged, a UScrollBox's OnUserScrolled and a UComboBoxString's OnSelectionChanged are
// dynamic multicast delegates: arrays of (object, function name) entries the engine walks, through ProcessEvent, when Slate
// raises the event. BindDelegate appends one entry that names the widget itself and a function the game never dispatches (the
// rule: our code never calls one on a widget it binds; no call in the game's Blueprint corpus; foreign calls counted at 0),
// a different one per delegate of a widget so the catcher knows which fired: OnClicked, OnTextCommitted, OnExpansionChanged,
// OnValueChanged, OnUserScrolled and OnSelectionChanged name `Widget.ForceLayoutPrepass`; OnTextChanged, OnHovered and
// OnPressed name `Widget.InvalidateLayoutAndVolatility`; OnUnhovered and OnReleased name `Widget.ResetCursor`. One
// game_thread interceptor per such function finds (`self`, that function) in the table of our bound delegates, calls the
// handler with the delegate's own parameter buffer and cancels the dispatch; any other widget's call passes untouched. A hash
// map with no cap: a foreign call costs one probe however many delegates are bound. The entry sits in an ENGINE-allocated
// array, grown the way save_record::ReplaceArray grows any engine TArray. Engine-wrapper layer (principle 7): no gameplay, no
// coop state. Game thread only.

#pragma once

#include <cstdint>

namespace ue_wrap::widget_click {

// Called on the game thread inside the delegate's dispatch. `params` is the delegate's own parameter buffer, untouched
// (OnClicked, OnHovered, OnUnhovered, OnPressed and OnReleased have none; OnTextChanged carries an FText at +0;
// OnTextCommitted an FText at +0 and the commit method byte at +ftext_utils::kFTextSize; OnExpansionChanged the area at +0 and
// the new state at +8; OnValueChanged the new value as a float at +0; OnUserScrolled the new offset as a float at +0;
// OnSelectionChanged the chosen option as an FString at +0 and the ESelectInfo byte at +16), and may be null: a handler that
// reads it checks.
using Handler = void (*)(void* widget, void* params);

// Binds `widget`'s delegate named `property` (L"OnClicked", L"OnHovered", L"OnUnhovered", L"OnPressed", L"OnReleased",
// L"OnTextChanged", L"OnTextCommitted", an ExpandableArea's L"OnExpansionChanged", a Slider's L"OnValueChanged", a
// ScrollBox's L"OnUserScrolled" or a ComboBoxString's L"OnSelectionChanged") to the catcher and records `handler` for it.
// An area's expansion shares OnClicked's function (an area has no click) and carries the area at +0 and the new state's
// bool at +8; a slider's value and a scroll box's offset share it too and carry one float at +0, and a combo box's choice
// shares it and carries an FString and a byte. The live signature is
// checked against that layout before the first bind. Registers the target's interceptor on its first bind. A delegate
// already bound is left as it is (true). False, with the reason logged, when the property is not one of these, the widget
// holds or once held the other delegate that shares this one's function, the widget is not of the class whose signature is
// checked (a SpinBox's OnValueChanged is refused), the class, the offset, the function or its name did not resolve, or the
// engine array could not be grown; nothing is bound then.
bool BindDelegate(void* widget, const wchar_t* property, Handler handler);

// BindDelegate for a button's OnClicked.
bool BindClicked(void* button, Handler onClicked);

// [dev] A red arm's seam: the size `property`'s signature check expects of its last parameter becomes `size` (wrong on
// purpose), and the check is made again at the next bind, so a bind of that property must be refused. A property with no
// signature check is left as it is; -1 restores the layout in the table. Game thread only, before the bind.
void DevExpectLastSize(const wchar_t* property, int32_t size);

// True when `property`'s live signature was read and differs from the layout its handler reads, so a refused bind of it was
// refused for that and not for a class that did not load or a property that did not resolve.
bool SignatureRefused(const wchar_t* property);

// Stops catching `widget`'s `property`. The engine's array keeps its entry, so the table keeps the widget's row, handler
// cleared, to remember that the function belongs to this property for the widget's life: a later bind of another property of
// the widget that shares the function is refused (its event would reach the wrong handler), and a bind of the same
// property takes the row back. The call is no longer caught, so the real function runs once per event, a layout call that
// changes nothing. Touches no engine object, so it is safe on a widget that died with its menu; the row of a dead widget
// is swept.
void UnbindDelegate(void* widget, const wchar_t* property);

// UnbindDelegate for every delegate of `widget`.
void Unbind(void* widget);

// UnbindDelegate for a button's OnClicked.
void UnbindClicked(void* button);

}  // namespace ue_wrap::widget_click
